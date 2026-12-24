#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <utility>
#include <vector>

#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>

#include "errors/options_errors.h"
#include "options/options_option_type.h"

namespace AqualinkAutomate::Options::Auth
{

	/// Identity-system (authN/authZ) settings — docs/auth-redesign.md §10.
	struct tagAuthSettings
	{
		static const std::string& AreaName()
		{
			static const std::string AREA_NAME{ "Authentication" };
			return AREA_NAME;
		}

		tagAuthSettings() = default;

		/// Global posture: false (the default, "disabled") preserves historical
		/// behaviour — no identity resolution, every PDP decision is Permit.
		/// True ("enabled") resolves every request to a Subject and gates routes
		/// through the PolicyEngine (anonymous == the Guest group).
		bool auth_mode_enabled{ false };

		/// Directory for the auth state (JWT signing keys; users/groups/keys
		/// stores in later slices).  EMPTY resolves the platform's secure state
		/// directory at startup (SecureRuntimeStateDirectories).
		std::string auth_state_dir;

		/// Access-token lifetime in minutes (short-lived by design; refresh
		/// tokens arrive with the session flows in Slice 2).
		std::uint32_t jwt_access_ttl_minutes{ 15 };

		/// Headless first-admin bootstrap: create this administrator at startup
		/// when auth-mode is enabled and NO users exist (idempotent otherwise).
		/// The password comes from bootstrap_admin_password_file or the
		/// AQUALINK_BOOTSTRAP_ADMIN_PASSWORD environment variable — never the
		/// bare command line (process listings leak it).
		std::string bootstrap_admin_username;

		/// File whose first line (whitespace-trimmed) is the bootstrap
		/// administrator's password.
		std::string bootstrap_admin_password_file;

		/// Addresses of trusted reverse proxies (CIDR).  Their X-Forwarded-For is
		/// honoured, and their identity headers when auth_provider_proxy is set.
		std::vector<std::string> proxy_trusted_cidrs;

		/// Sign users in from the headers a trusted reverse proxy adds.
		bool auth_provider_proxy{ false };

		std::string proxy_user_header{ "Remote-User" };
		std::string proxy_id_header;                      ///< Empty: the username is the id.
		std::string proxy_groups_header{ "Remote-Groups" };
		char proxy_group_separator{ ',' };

		/// Provider group -> app group.
		std::vector<std::pair<std::string, std::string>> proxy_group_map;

		/// App group given to every proxy user (empty: none).
		std::string proxy_default_group;

		/// Sign users in through an OpenID Connect provider.
		bool auth_provider_oidc{ false };

		std::string oidc_issuer;
		std::string oidc_client_id;

		/// File whose first line is the client secret; alternatively the
		/// AQUALINK_OIDC_CLIENT_SECRET environment variable.  Neither: a public client.
		std::string oidc_client_secret_file;

		std::string oidc_redirect_uri;
		std::string oidc_scopes{ "openid profile" };
		std::string oidc_username_claim{ "preferred_username" };
		std::string oidc_groups_claim{ "groups" };
		std::vector<std::pair<std::string, std::string>> oidc_group_map;
		std::string oidc_default_group;

		/// PEM file with extra certificate authorities to trust for the provider.
		std::string oidc_ca_file;
	};
	using AuthSettings = tagAuthSettings;

	class OptionsProcessor
	{
	private:
		AppOptionPtr OPTION_AUTH_MODE{ make_appoption("auth-mode", "Identity system mode: 'disabled' (default) or 'enabled' (users must sign in, and the app applies entitlements)", boost::program_options::value<std::string>()->default_value("disabled")) };
		AppOptionPtr OPTION_AUTH_STATE_DIR{ make_appoption("auth-state-dir", "Directory for the authentication state. If empty, the app uses the secure state directory of the platform", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_JWT_ACCESS_TTL{ make_appoption("jwt-access-ttl", "Lifetime of an access token, in minutes", boost::program_options::value<std::uint32_t>()->default_value(15)) };
		AppOptionPtr OPTION_BOOTSTRAP_ADMIN{ make_appoption("bootstrap-admin", "Create this administrator at startup if auth-mode is enabled and there are no users. The password comes from --bootstrap-admin-password-file or AQUALINK_BOOTSTRAP_ADMIN_PASSWORD", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_BOOTSTRAP_PASSWORD_FILE{ make_appoption("bootstrap-admin-password-file", "File that has the password of the bootstrap administrator on its first line", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_PROXY_TRUSTED_CIDR{ make_appoption("auth-proxy-trusted-cidr", "Address block of a trusted reverse proxy (example: 10.0.0.5/32, repeatable). The app uses X-Forwarded-For only from these addresses", boost::program_options::value<std::vector<std::string>>()->composing()) };
		AppOptionPtr OPTION_PROVIDER_PROXY{ make_appoption("auth-provider-proxy", "Sign in users from the identity headers of a trusted reverse proxy (requires --auth-mode enabled and --auth-proxy-trusted-cidr)", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_PROXY_USER_HEADER{ make_appoption("auth-proxy-header", "Header that contains the username", boost::program_options::value<std::string>()->default_value("Remote-User")) };
		AppOptionPtr OPTION_PROXY_ID_HEADER{ make_appoption("auth-proxy-id-header", "Header that contains a user ID that does not change (default: the username is the ID)", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_PROXY_GROUPS_HEADER{ make_appoption("auth-proxy-groups-header", "Header that contains the groups of the user at the provider", boost::program_options::value<std::string>()->default_value("Remote-Groups")) };
		AppOptionPtr OPTION_PROXY_GROUP_SEPARATOR{ make_appoption("auth-proxy-group-separator", "One character between the groups in the groups header", boost::program_options::value<std::string>()->default_value(",")) };
		AppOptionPtr OPTION_PROXY_GROUP_MAP{ make_appoption("auth-proxy-group-map", "Map of a provider group to an app group: provider-group=App Group (repeatable). A group without a map gives no access", boost::program_options::value<std::vector<std::string>>()->composing()) };
		AppOptionPtr OPTION_PROXY_DEFAULT_GROUP{ make_appoption("auth-proxy-default-group", "App group for each user that the proxy signs in (default: none)", boost::program_options::value<std::string>()) };

		AppOptionPtr OPTION_PROVIDER_OIDC{ make_appoption("auth-provider-oidc", "Sign in users through an OpenID Connect provider (requires --auth-mode enabled, --oidc-issuer, --oidc-client-id and --oidc-redirect-uri)", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_OIDC_ISSUER{ make_appoption("oidc-issuer", "Issuer URL of the provider, the same as in its discovery document", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_OIDC_CLIENT_ID{ make_appoption("oidc-client-id", "Client ID that you registered at the provider", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_OIDC_CLIENT_SECRET_FILE{ make_appoption("oidc-client-secret-file", "File that has the client secret on its first line (or set AQUALINK_OIDC_CLIENT_SECRET). A public client uses no secret", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_OIDC_REDIRECT_URI{ make_appoption("oidc-redirect-uri", "Address to which the provider sends the browser after the login, the same as at the provider", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_OIDC_SCOPES{ make_appoption("oidc-scopes", "Scopes, with a space between them. openid is necessary", boost::program_options::value<std::string>()->default_value("openid profile")) };
		AppOptionPtr OPTION_OIDC_USERNAME_CLAIM{ make_appoption("oidc-username-claim", "Claim that contains the username", boost::program_options::value<std::string>()->default_value("preferred_username")) };
		AppOptionPtr OPTION_OIDC_GROUPS_CLAIM{ make_appoption("oidc-groups-claim", "Claim that contains the groups of the user at the provider", boost::program_options::value<std::string>()->default_value("groups")) };
		AppOptionPtr OPTION_OIDC_GROUP_MAP{ make_appoption("oidc-group-map", "Map of a provider group to an app group: provider-group=App Group (repeatable). A group without a map gives no access", boost::program_options::value<std::vector<std::string>>()->composing()) };
		AppOptionPtr OPTION_OIDC_DEFAULT_GROUP{ make_appoption("oidc-default-group", "App group for each user who signs in through the provider (default: none)", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_OIDC_CA_FILE{ make_appoption("oidc-ca-file", "PEM file with a private certificate authority for the provider. The app trusts it in addition to those of the system", boost::program_options::value<std::string>()) };

		const std::vector<AppOptionPtr> AuthOptionsCollection
		{
			OPTION_AUTH_MODE,
			OPTION_AUTH_STATE_DIR,
			OPTION_JWT_ACCESS_TTL,
			OPTION_BOOTSTRAP_ADMIN,
			OPTION_BOOTSTRAP_PASSWORD_FILE,
			OPTION_PROXY_TRUSTED_CIDR,
			OPTION_PROVIDER_PROXY,
			OPTION_PROXY_USER_HEADER,
			OPTION_PROXY_ID_HEADER,
			OPTION_PROXY_GROUPS_HEADER,
			OPTION_PROXY_GROUP_SEPARATOR,
			OPTION_PROXY_GROUP_MAP,
			OPTION_PROXY_DEFAULT_GROUP,
			OPTION_PROVIDER_OIDC,
			OPTION_OIDC_ISSUER,
			OPTION_OIDC_CLIENT_ID,
			OPTION_OIDC_CLIENT_SECRET_FILE,
			OPTION_OIDC_REDIRECT_URI,
			OPTION_OIDC_SCOPES,
			OPTION_OIDC_USERNAME_CLAIM,
			OPTION_OIDC_GROUPS_CLAIM,
			OPTION_OIDC_GROUP_MAP,
			OPTION_OIDC_DEFAULT_GROUP,
			OPTION_OIDC_CA_FILE
		};

	public:
		using SettingsType = AuthSettings;

	public:
		std::string Name() const { return SettingsType::AreaName(); }
		boost::program_options::options_description Options() const;

		void Validate(const boost::program_options::variables_map& vm) const;
		std::expected<SettingsType, ErrorCodes::Options_ErrorCodes> Process(boost::program_options::variables_map& vm) const;
	};

}
// namespace AqualinkAutomate::Options::Auth
