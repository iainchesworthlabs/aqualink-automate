#pragma once

#include "auth/proxy_identity.h"
#include "auth/session_service.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char AUTH_PROXY_ROUTE_URL[] = "/api/auth/proxy";

	// True when the request being dispatched comes from a trusted proxy and names
	// a signed-in user.  Shared with /api/auth/me so the web UI knows whether to
	// call this route.
	bool CanSignInByProxy(const HTTP::Request& req, const Auth::ProxyIdentityConfig& config);

	// POST (no body) -> 200 { access_token, refresh_token, session_id } | 401 |
	// 403 (the account is disabled or cannot be created).
	//
	// Exchanges the identity headers added by a trusted reverse proxy for an
	// ordinary session, so everything after sign-in (refresh, revocation, the
	// WebSocket credential) works as it does for a password login.  Registered
	// only when --auth-provider-proxy is set.
	//
	// Deliberately declares NO RequiredAccess: this is how a subject ACQUIRES
	// entitlements.
	class WebRoute_AuthProxy : public Interfaces::IWebRoute<AUTH_PROXY_ROUTE_URL>
	{
	public:
		WebRoute_AuthProxy(Auth::SessionService& sessions, Auth::ProxyIdentityConfig config);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

	private:
		Auth::SessionService& m_Sessions;
		Auth::ProxyIdentityConfig m_Config;
	};

}
// namespace AqualinkAutomate::HTTP
