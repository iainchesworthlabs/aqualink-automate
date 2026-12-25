#pragma once

#include <memory>

#include <boost/asio/any_io_executor.hpp>

#include "auth/oidc_client.h"
#include "auth/session_service.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char AUTH_OIDC_START_ROUTE_URL[] = "/api/auth/oidc/start";
	inline constexpr char AUTH_OIDC_FINISH_ROUTE_URL[] = "/api/auth/oidc/finish";

	// Sign-in through an OpenID Connect provider.  Both routes are registered only
	// with --auth-provider-oidc and declare NO RequiredAccess: this is how a
	// subject ACQUIRES entitlements.

	// POST (no body) -> 200 { authorization_url, state } | 502 when the provider
	// cannot be reached or is not set up correctly.
	class WebRoute_AuthOidcStart : public Interfaces::IWebRoute<AUTH_OIDC_START_ROUTE_URL>
	{
	public:
		WebRoute_AuthOidcStart(std::shared_ptr<Auth::OidcClient> client, boost::asio::any_io_executor executor);

		bool IsAsyncRoute() const override { return true; }
		void OnRequestAsync(const HTTP::Request& req, AsyncCompletion complete) override;
		HTTP::Response OnRequest(const HTTP::Request& req) final;

	private:
		std::shared_ptr<Auth::OidcClient> m_Client;
		boost::asio::any_io_executor m_Executor;
	};

	// POST { code, state } -> 200 { access_token, refresh_token, session_id } |
	// 400 | 401 | 403 (the account is disabled or cannot be created).
	class WebRoute_AuthOidcFinish : public Interfaces::IWebRoute<AUTH_OIDC_FINISH_ROUTE_URL>
	{
	public:
		WebRoute_AuthOidcFinish(std::shared_ptr<Auth::OidcClient> client, Auth::SessionService& sessions, boost::asio::any_io_executor executor);

		bool IsAsyncRoute() const override { return true; }
		void OnRequestAsync(const HTTP::Request& req, AsyncCompletion complete) override;
		HTTP::Response OnRequest(const HTTP::Request& req) final;

	private:
		std::shared_ptr<Auth::OidcClient> m_Client;
		Auth::SessionService& m_Sessions;
		boost::asio::any_io_executor m_Executor;
	};

}
// namespace AqualinkAutomate::HTTP
