#include <chrono>
#include <cstdint>
#include <format>
#include <stdexcept>

#include <boost/asio/cancel_after.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/asio/ssl/host_name_verification.hpp>
#include <boost/asio/this_coro.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/url/parse.hpp>
#include <boost/url/url.hpp>

#include "alerting/webhook_tls.h"
#include "http/client/http_fetch.h"

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = boost::beast::http;
namespace ssl = boost::asio::ssl;
using tcp = boost::asio::ip::tcp;

namespace AqualinkAutomate::HTTP::Client
{

	namespace
	{
		constexpr std::chrono::seconds FETCH_TIMEOUT{ 10 };
		constexpr std::uint64_t MAX_RESPONSE_BYTES{ 1024 * 1024 };

		using WireRequest = http::request<http::string_body>;

		WireRequest BuildRequest(const boost::urls::url& url, const FetchRequest& request)
		{
			const std::string target{ url.encoded_resource() };

			WireRequest wire{ request.FormBody.empty() ? http::verb::get : http::verb::post, target.empty() ? "/" : target, 11 };
			wire.set(http::field::host, std::string{ url.encoded_host_and_port() });
			wire.set(http::field::user_agent, "aqualink-automate");
			wire.set(http::field::accept, "application/json");

			for (const auto& [name, value] : request.Headers)
			{
				wire.set(name, value);
			}

			if (!request.FormBody.empty())
			{
				wire.set(http::field::content_type, "application/x-www-form-urlencoded");
				wire.body() = request.FormBody;
			}

			wire.prepare_payload();

			return wire;
		}

		template<typename Stream>
		asio::awaitable<FetchResponse> Exchange(Stream& stream, const WireRequest& wire)
		{
			co_await http::async_write(stream, wire, asio::use_awaitable);

			beast::flat_buffer buffer;
			http::response_parser<http::string_body> parser;
			parser.body_limit(MAX_RESPONSE_BYTES);
			co_await http::async_read(stream, buffer, parser, asio::use_awaitable);

			FetchResponse response;
			response.Status = parser.get().result_int();
			response.Body = std::move(parser.get().body());

			co_return response;
		}

		asio::awaitable<FetchResponse> Attempt(FetchRequest request, std::string ca_file)
		{
			const boost::urls::url url{ boost::urls::parse_uri(request.Url).value() };
			const bool use_tls = (boost::urls::scheme::https == url.scheme_id());
			const std::string host = url.host_address();
			const std::string port = url.has_port() ? std::string{ url.port() } : std::string{ use_tls ? "443" : "80" };
			const auto wire = BuildRequest(url, request);

			auto executor = co_await asio::this_coro::executor;
			tcp::resolver resolver(executor);
			const auto endpoints = co_await resolver.async_resolve(host, port, asio::use_awaitable);

			if (!use_tls)
			{
				beast::tcp_stream stream(executor);
				co_await stream.async_connect(endpoints, asio::use_awaitable);
				co_return co_await Exchange(stream, wire);
			}

			ssl::context context(ssl::context::tls_client);
			Alerting::ApplyClientTlsVerification(context);

			if (!ca_file.empty())
			{
				context.load_verify_file(ca_file);
			}

			beast::ssl_stream<beast::tcp_stream> stream(executor, context);
			stream.set_verify_callback(ssl::host_name_verification(host));

			// SNI carries names only (RFC 6066 §3).
			if ((boost::urls::host_type::name == url.host_type()) && !SSL_set_tlsext_host_name(stream.native_handle(), host.c_str()))
			{
				throw std::runtime_error("could not set the TLS server name");
			}

			co_await beast::get_lowest_layer(stream).async_connect(endpoints, asio::use_awaitable);
			co_await stream.async_handshake(ssl::stream_base::client, asio::use_awaitable);

			// The response length is known from HTTP, so a peer that skips the TLS
			// shutdown costs nothing; do not wait for one.
			co_return co_await Exchange(stream, wire);
		}
	}
	// anonymous namespace

	bool IsConfidentialUrl(std::string_view url)
	{
		const auto parsed = boost::urls::parse_uri(url);

		if (!parsed || parsed->encoded_host().empty() || parsed->has_userinfo())
		{
			return false;
		}

		if (boost::urls::scheme::https == parsed->scheme_id())
		{
			return true;
		}

		const auto host = parsed->host_address();

		return (boost::urls::scheme::http == parsed->scheme_id()) && (("localhost" == host) || ("127.0.0.1" == host) || ("::1" == host));
	}

	FetchFn MakeFetch(std::string ca_file)
	{
		return [ca_file = std::move(ca_file)](FetchRequest request) -> asio::awaitable<FetchResponse>
		{
			// Copied into the coroutine: the closure can go away while it is suspended.
			return [](FetchRequest request, std::string ca_file) -> asio::awaitable<FetchResponse>
			{
				if (!IsConfidentialUrl(request.Url))
				{
					throw std::runtime_error(std::format("refusing to use {}: https is required", request.Url));
				}

				const std::string url = request.Url;

				try
				{
					auto executor = co_await asio::this_coro::executor;
					co_return co_await asio::co_spawn(executor, Attempt(std::move(request), std::move(ca_file)), asio::cancel_after(FETCH_TIMEOUT, asio::use_awaitable));
				}
				catch (const boost::system::system_error& ex)
				{
					const bool timed_out = (asio::error::operation_aborted == ex.code());
					throw std::runtime_error(std::format("{}: {}", url, timed_out ? std::string{ "timed out" } : ex.code().message()));
				}
			}(std::move(request), ca_file);
		};
	}

}
// namespace AqualinkAutomate::HTTP::Client
