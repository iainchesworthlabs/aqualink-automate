#include <source_location>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include "http/server/routing/routing.h"
#include "http/server/server_fields.h"
#include "http/webroute_auth_proxy.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{

	bool CanSignInByProxy(const HTTP::Request& req, const Auth::ProxyIdentityConfig& config)
	{
		return Routing::CurrentPeerIsTrustedProxy() && Auth::ReadProxyIdentity(req, config).has_value();
	}

	WebRoute_AuthProxy::WebRoute_AuthProxy(Auth::SessionService& sessions, Auth::ProxyIdentityConfig config) :
		m_Sessions(sessions),
		m_Config(std::move(config))
	{
	}

	HTTP::Response WebRoute_AuthProxy::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_AuthProxy::OnRequest", std::source_location::current());

		const auto make_response = [&req](HTTP::Status status, const nlohmann::json& body)
		{
			HTTP::Response resp{ status, req.version() };
			resp.set(boost::beast::http::field::server, ServerFields::Server());
			resp.set(boost::beast::http::field::content_type, ContentTypes::APPLICATION_JSON);
			resp.keep_alive(req.keep_alive());
			resp.body() = body.dump();
			resp.prepare_payload();
			return resp;
		};

		if (boost::beast::http::verb::post != req.method())
		{
			return make_response(HTTP::Status::method_not_allowed, { { "error", "POST required" } });
		}

		// The peer check comes FIRST: without it the headers are just client input.
		// Both failures give one answer, so a caller cannot probe the trusted list.
		if (!Routing::CurrentPeerIsTrustedProxy())
		{
			return make_response(HTTP::Status::unauthorized, { { "error", "No proxy sign-in available" } });
		}

		auto profile = Auth::ReadProxyIdentity(req, m_Config);

		if (!profile.has_value())
		{
			return make_response(HTTP::Status::unauthorized, { { "error", "No proxy sign-in available" } });
		}

		const auto user_agent = req.find(boost::beast::http::field::user_agent);

		const auto result = m_Sessions.LoginExternal(
			*profile,
			std::string{ Routing::CurrentPeerIp() },
			(req.end() != user_agent) ? std::string{ user_agent->value() } : std::string{});

		if (!result.Success)
		{
			return make_response(HTTP::Status::forbidden, { { "error", result.Error } });
		}

		return make_response(HTTP::Status::ok,
			{
				{ "access_token", result.AccessToken },
				{ "refresh_token", result.RefreshToken },
				{ "session_id", result.SessionId },
				{ "token_type", "Bearer" }
			});
	}

}
// namespace AqualinkAutomate::HTTP
