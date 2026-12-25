#include <format>
#include <source_location>
#include <string>
#include <utility>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <nlohmann/json.hpp>

#include "http/server/routing/routing.h"
#include "http/server/server_fields.h"
#include "http/webroute_auth_oidc.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		HTTP::Response MakeJsonResponse(unsigned version, bool keep_alive, HTTP::Status status, const nlohmann::json& body)
		{
			HTTP::Response resp{ status, version };
			resp.set(boost::beast::http::field::server, ServerFields::Server());
			resp.set(boost::beast::http::field::content_type, ContentTypes::APPLICATION_JSON);
			resp.keep_alive(keep_alive);
			resp.body() = body.dump();
			resp.prepare_payload();
			return resp;
		}

		// IsAsyncRoute() means the router never dispatches to OnRequest.
		HTTP::Response DeferredRouteError(const HTTP::Request& req)
		{
			return MakeJsonResponse(req.version(), req.keep_alive(), HTTP::Status::internal_server_error, { { "error", "OIDC sign-in is a deferred-response route" } });
		}

		// The coroutines are free functions: everything they use lives in their own
		// frame, not in a route or a closure.
		boost::asio::awaitable<void> RunStart(std::shared_ptr<Auth::OidcClient> client, unsigned version, bool keep_alive, Interfaces::IWebRouteBase::AsyncCompletion complete)
		{
			const auto result = co_await client->Start();

			if (!result.Error.empty())
			{
				LogWarning(Channel::Web, [&] { return std::format("OIDC sign-in could not start: {}", result.Error); });
				complete(MakeJsonResponse(version, keep_alive, HTTP::Status::bad_gateway, { { "error", "The sign-in provider is not available" } }));
				co_return;
			}

			complete(MakeJsonResponse(version, keep_alive, HTTP::Status::ok, { { "authorization_url", result.AuthorizationUrl }, { "state", result.State } }));
		}

		boost::asio::awaitable<void> RunFinish(std::shared_ptr<Auth::OidcClient> client, Auth::SessionService& sessions, std::string code, std::string state, std::string peer_ip, std::string user_agent, unsigned version, bool keep_alive, Interfaces::IWebRouteBase::AsyncCompletion complete)
		{
			const auto identity = co_await client->Finish(std::move(code), std::move(state));

			if (!identity.Profile.has_value())
			{
				LogWarning(Channel::Web, [&] { return std::format("OIDC sign-in from {} failed: {}", peer_ip, identity.Error); });
				complete(MakeJsonResponse(version, keep_alive, HTTP::Status::unauthorized, { { "error", "Sign-in failed" } }));
				co_return;
			}

			const auto login = sessions.LoginExternal(*identity.Profile, std::move(peer_ip), std::move(user_agent));

			if (!login.Success)
			{
				complete(MakeJsonResponse(version, keep_alive, HTTP::Status::forbidden, { { "error", login.Error } }));
				co_return;
			}

			complete(MakeJsonResponse(version, keep_alive, HTTP::Status::ok,
				{
					{ "access_token", login.AccessToken },
					{ "refresh_token", login.RefreshToken },
					{ "session_id", login.SessionId },
					{ "token_type", "Bearer" }
				}));
		}
	}
	// anonymous namespace

	WebRoute_AuthOidcStart::WebRoute_AuthOidcStart(std::shared_ptr<Auth::OidcClient> client, boost::asio::any_io_executor executor) :
		m_Client(std::move(client)),
		m_Executor(std::move(executor))
	{
	}

	void WebRoute_AuthOidcStart::OnRequestAsync(const HTTP::Request& req, AsyncCompletion complete)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_AuthOidcStart::OnRequestAsync", std::source_location::current());

		if (boost::beast::http::verb::post != req.method())
		{
			complete(MakeJsonResponse(req.version(), req.keep_alive(), HTTP::Status::method_not_allowed, { { "error", "POST required" } }));
			return;
		}

		boost::asio::co_spawn(m_Executor, RunStart(m_Client, req.version(), req.keep_alive(), std::move(complete)), boost::asio::detached);
	}

	HTTP::Response WebRoute_AuthOidcStart::OnRequest(const HTTP::Request& req)
	{
		return DeferredRouteError(req);
	}

	WebRoute_AuthOidcFinish::WebRoute_AuthOidcFinish(std::shared_ptr<Auth::OidcClient> client, Auth::SessionService& sessions, boost::asio::any_io_executor executor) :
		m_Client(std::move(client)),
		m_Sessions(sessions),
		m_Executor(std::move(executor))
	{
	}

	void WebRoute_AuthOidcFinish::OnRequestAsync(const HTTP::Request& req, AsyncCompletion complete)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_AuthOidcFinish::OnRequestAsync", std::source_location::current());

		if (boost::beast::http::verb::post != req.method())
		{
			complete(MakeJsonResponse(req.version(), req.keep_alive(), HTTP::Status::method_not_allowed, { { "error", "POST required" } }));
			return;
		}

		const auto body = nlohmann::json::parse(req.body(), nullptr, false);

		if (!body.is_object() || !body.contains("code") || !body["code"].is_string() || !body.contains("state") || !body["state"].is_string())
		{
			complete(MakeJsonResponse(req.version(), req.keep_alive(), HTTP::Status::bad_request, { { "error", "Expected JSON body with code and state" } }));
			return;
		}

		// Read before the coroutine suspends: neither outlives this call.
		std::string peer_ip{ Routing::CurrentPeerIp() };
		const auto user_agent = req.find(boost::beast::http::field::user_agent);
		std::string agent = (req.end() != user_agent) ? std::string{ user_agent->value() } : std::string{};

		boost::asio::co_spawn(m_Executor,
			RunFinish(m_Client, m_Sessions, body["code"].get<std::string>(), body["state"].get<std::string>(), std::move(peer_ip), std::move(agent), req.version(), req.keep_alive(), std::move(complete)),
			boost::asio::detached);
	}

	HTTP::Response WebRoute_AuthOidcFinish::OnRequest(const HTTP::Request& req)
	{
		return DeferredRouteError(req);
	}

}
// namespace AqualinkAutomate::HTTP
