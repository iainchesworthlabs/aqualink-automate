#include <chrono>
#include <exception>
#include <format>
#include <source_location>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/asio/ssl/host_name_verification.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/url/parse.hpp>
#include <boost/url/url_view.hpp>

#include <nlohmann/json.hpp>

#include "alerting/webhook_sink.h"
#include "alerting/webhook_tls.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace beast = boost::beast;
namespace http = boost::beast::http;
namespace asio = boost::asio;
namespace ssl = boost::asio::ssl;
using tcp = boost::asio::ip::tcp;

namespace AqualinkAutomate::Alerting
{
	namespace
	{
		constexpr std::chrono::seconds WEBHOOK_TIMEOUT{ 10 };

		// Everything needed for one POST.
		struct OutboundRequest
		{
			bool use_tls{ false };
			std::string host;
			std::string port;
			std::string host_header;   // with the port when the URL names one
			std::string target;
			std::string content_type;
			std::string body;
			std::vector<std::pair<std::string, std::string>> headers;
		};

		http::request<http::string_body> BuildRequest(const OutboundRequest& outbound)
		{
			http::request<http::string_body> req{ http::verb::post, outbound.target, 11 };
			req.set(http::field::host, outbound.host_header);
			req.set(http::field::user_agent, "aqualink-automate");
			req.set(http::field::content_type, outbound.content_type);
			for (const auto& [name, value] : outbound.headers)
			{
				req.set(name, value);
			}
			req.body() = outbound.body;
			req.prepare_payload();
			return req;
		}

		// An answer outside 2xx means the receiver got the alert and refused it (bad
		// token, wrong URL, server fault). It is not a transport failure, so it is not
		// retried, but it must be visible: the user believes that alerts are delivered.
		void LogIfRejected(const std::string& host, unsigned int status)
		{
			if (status < 200 || status >= 300)
			{
				LogWarning(Channel::Web, [&host, status] { return std::format("Alert webhook POST to {} was rejected with HTTP status {}", host, status); });
			}
		}

		// One HTTP attempt over a plain TCP stream.  Returns the HTTP status; throws on
		// any transport failure.
		asio::awaitable<unsigned int> AttemptHttp(OutboundRequest outbound)
		{
			auto executor = co_await asio::this_coro::executor;
			tcp::resolver resolver(executor);
			beast::tcp_stream stream(executor);

			auto results = co_await resolver.async_resolve(outbound.host, outbound.port, asio::use_awaitable);
			stream.expires_after(WEBHOOK_TIMEOUT);
			co_await stream.async_connect(results, asio::use_awaitable);

			auto req = BuildRequest(outbound);
			stream.expires_after(WEBHOOK_TIMEOUT);
			co_await http::async_write(stream, req, asio::use_awaitable);

			beast::flat_buffer buffer;
			http::response<http::string_body> res;
			co_await http::async_read(stream, buffer, res, asio::use_awaitable);
			LogIfRejected(outbound.host, res.result_int());

			beast::error_code ec;
			stream.socket().shutdown(tcp::socket::shutdown_both, ec);
			co_return res.result_int();
		}

		// One HTTPS attempt over a TLS stream.  As AttemptHttp().
		asio::awaitable<unsigned int> AttemptHttps(OutboundRequest outbound)
		{
			auto executor = co_await asio::this_coro::executor;
			tcp::resolver resolver(executor);

			ssl::context ctx(ssl::context::tls_client);

			// Authenticate the server certificate.  Without this a freshly constructed
			// Boost.Asio ssl::context defaults to verify_none, so the handshake would
			// succeed against ANY certificate (self-signed, expired, wrong-host) and an
			// on-path attacker could transparently MITM the webhook -- "https://" would
			// give encryption but no authentication.  ApplyClientTlsVerification loads
			// the trust store and sets verify_peer; the per-stream hostname check below
			// mirrors the MQTT client (mqtt_client.cpp).
			ApplyClientTlsVerification(ctx);

			beast::ssl_stream<beast::tcp_stream> stream(executor, ctx);
			stream.set_verify_callback(ssl::host_name_verification(outbound.host));

			// SNI is mandatory for most modern TLS servers.
			if (!SSL_set_tlsext_host_name(stream.native_handle(), outbound.host.c_str()))
			{
				throw beast::system_error{ beast::error_code{ static_cast<int>(::ERR_get_error()), asio::error::get_ssl_category() } };
			}

			auto results = co_await resolver.async_resolve(outbound.host, outbound.port, asio::use_awaitable);
			beast::get_lowest_layer(stream).expires_after(WEBHOOK_TIMEOUT);
			co_await beast::get_lowest_layer(stream).async_connect(results, asio::use_awaitable);

			co_await stream.async_handshake(ssl::stream_base::client, asio::use_awaitable);

			auto req = BuildRequest(outbound);
			beast::get_lowest_layer(stream).expires_after(WEBHOOK_TIMEOUT);
			co_await http::async_write(stream, req, asio::use_awaitable);

			beast::flat_buffer buffer;
			http::response<http::string_body> res;
			co_await http::async_read(stream, buffer, res, asio::use_awaitable);
			LogIfRejected(outbound.host, res.result_int());

			beast::error_code ec;
			co_await stream.async_shutdown(asio::redirect_error(asio::use_awaitable, ec));
			co_return res.result_int();
		}

		// Run the POST with a single retry; on final failure, log and drop so the
		// main loop is never affected by an unreachable webhook.
		asio::awaitable<WebhookSink::Delivery> RunWithRetry(OutboundRequest outbound)
		{
			WebhookSink::Delivery delivery;
			for (int attempt = 1; attempt <= 2; ++attempt)
			{
				try
				{
					if (outbound.use_tls)
					{
						delivery.http_status = co_await AttemptHttps(outbound);
					}
					else
					{
						delivery.http_status = co_await AttemptHttp(outbound);
					}
					delivery.ok = (delivery.http_status >= 200) && (delivery.http_status < 300);
					delivery.error.clear();
					break;
				}
				catch (const std::exception& ex)   // NOSONAR(cpp:S1181) — boundary: runs in a co_spawn coroutine; ANY escaping exception would skip the bookkeeping in the completion handler. Retries, then logs and drops so an unreachable webhook never affects the main loop.
				{
					delivery.error = ex.what();
				}
			}

			if (!delivery.error.empty())
			{
				LogWarning(Channel::Web, [&outbound, &delivery] { return std::format("Alert webhook POST to {} failed (dropped): {}", outbound.host, delivery.error); });
			}

			delivery.ts = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
			co_return delivery;
		}
	}
	// unnamed namespace

	namespace
	{
		// Parse an http/https URL into connection components. Returns false (and
		// leaves `outbound` unspecified) for an empty or non-http(s) URL.
		bool ParseWebhookUrl(const std::string& url, OutboundRequest& outbound)
		{
			if (url.empty()) { return false; }

			auto parsed = boost::urls::parse_uri(url);
			if (!parsed) { return false; }

			const auto scheme = parsed->scheme();
			if (scheme != "http" && scheme != "https") { return false; }

			outbound.use_tls = (scheme == "https");
			outbound.host = parsed->host();
			if (outbound.host.empty()) { return false; }

			const char* const default_port = outbound.use_tls ? "443" : "80";
			outbound.port = parsed->has_port() ? std::string{ parsed->port() } : std::string{ default_port };
			outbound.host_header = parsed->has_port() ? std::format("{}:{}", outbound.host, outbound.port) : outbound.host;

			// The request target goes on the wire as written, so keep the percent-escapes:
			// path() and query() decode them, which corrupts the request line.
			std::string t{ parsed->encoded_path() };
			if (t.empty()) { t = "/"; }
			if (parsed->has_query()) { t += "?"; t += parsed->encoded_query(); }
			outbound.target = std::move(t);
			return true;
		}

		// https://docs.ntfy.sh/publish/ : the body is the message, and the title, the
		// priority and the tags (shown as emoji) are headers.
		void WriteNtfy(const AlertTransition& transition, OutboundRequest& outbound)
		{
			std::string title{ AlertConditionName(transition.condition) };
			if (!transition.raised)
			{
				title += " cleared";
			}
			else if (transition.reminder)
			{
				title += " (still active)";
			}

			outbound.content_type = "text/plain; charset=utf-8";
			outbound.body = transition.detail;
			outbound.headers.emplace_back("Title", std::move(title));
			outbound.headers.emplace_back("Priority", transition.raised ? "high" : "default");
			outbound.headers.emplace_back("Tags", transition.raised ? "warning" : "white_check_mark");
		}
	}
	// unnamed namespace

	WebhookSink::WebhookSink(boost::asio::io_context& io_context, ConfigProvider config_provider) :
		m_IoContext(io_context),
		m_ConfigProvider(std::move(config_provider)),
		m_Deliveries(std::make_shared<DeliveryState>())
	{
	}

	bool WebhookSink::IsPending() const
	{
		return m_Deliveries->pending > 0;
	}

	std::optional<WebhookSink::Delivery> WebhookSink::LastDelivery() const
	{
		return m_Deliveries->last;
	}

	std::string WebhookSink::BuildPayload(const AlertTransition& transition)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebhookSink::BuildPayload", std::source_location::current());

		nlohmann::json payload;
		payload["condition"] = transition.condition;
		payload["state"] = transition.raised ? "raised" : "cleared";
		payload["ts"] = transition.ts;
		payload["detail"] = transition.detail;

		// Structured values behind the detail prose (additive; omitted when the
		// transition carries none) so automations can act on the data without
		// parsing English text.
		if (transition.params.is_object() && !transition.params.empty())
		{
			payload["params"] = transition.params;
		}

		if (transition.reminder)
		{
			payload["reminder"] = true;
		}

		return payload.dump();
	}

	void WebhookSink::Post(const AlertTransition& transition)
	{
		Send(transition);
	}

	bool WebhookSink::PostTest()
	{
		AlertTransition transition;
		transition.condition = "test";
		transition.raised = true;
		transition.ts = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		transition.detail = "This is a test notification from Aqualink Automate.";
		return Send(transition);
	}

	bool WebhookSink::Send(const AlertTransition& transition)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebhookSink::Send", std::source_location::current());

		if (!m_ConfigProvider)
		{
			return false;
		}

		// Read the configuration fresh so a runtime preference change takes effect.
		const WebhookConfig config = m_ConfigProvider();

		OutboundRequest outbound;
		if (!ParseWebhookUrl(config.url, outbound))
		{
			return false;
		}

		if (WebhookFormat::Ntfy == config.format)
		{
			WriteNtfy(transition, outbound);
		}
		else
		{
			outbound.content_type = "application/json";
			outbound.body = BuildPayload(transition);
		}

		if (!config.authorization.empty())
		{
			outbound.headers.emplace_back("Authorization", config.authorization);
		}

		++m_Deliveries->pending;
		boost::asio::co_spawn(
			m_IoContext,
			RunWithRetry(std::move(outbound)),
			[deliveries = m_Deliveries](std::exception_ptr error, Delivery delivery)
			{
				--deliveries->pending;
				if (!error)
				{
					deliveries->last = std::move(delivery);
				}
			});
		return true;
	}

}
// namespace AqualinkAutomate::Alerting
