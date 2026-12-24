#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/entitlement_vocabulary.h"
#include "auth/group_store.h"
#include "auth/oidc_client.h"
#include "interfaces/iwebroute.h"
#include "options/options_auth_options.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char SIGNIN_PROVIDERS_ROUTE_URL[] = "/api/signin-providers";

	// GET how single sign-on is set up, so an administrator can check it without
	// the command line or the log: the options in effect, what each provider
	// group grants, and why the last OIDC sign-in failed.  Read-only, because the
	// options decide who is trusted.  Never returns the client secret.
	class WebRoute_SignInProviders : public Interfaces::IWebRoute<SIGNIN_PROVIDERS_ROUTE_URL>
	{
	public:
		// oidc_client: null when OIDC sign-in is off.
		WebRoute_SignInProviders(Options::Auth::AuthSettings settings, std::shared_ptr<Auth::GroupStore> groups, std::shared_ptr<Auth::OidcClient> oidc_client);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}

	private:
		Options::Auth::AuthSettings m_Settings;
		std::shared_ptr<Auth::GroupStore> m_Groups;
		std::shared_ptr<Auth::OidcClient> m_OidcClient;
	};

}
// namespace AqualinkAutomate::HTTP
