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
	};
	using AuthSettings = tagAuthSettings;

	class OptionsProcessor
	{
	private:
		AppOptionPtr OPTION_AUTH_MODE{ make_appoption("auth-mode", "identity system posture: 'disabled' (default; historical behaviour) or 'enabled' (login + entitlement enforcement)", boost::program_options::value<std::string>()->default_value("disabled")) };
		AppOptionPtr OPTION_AUTH_STATE_DIR{ make_appoption("auth-state-dir", "directory for authentication state (empty uses the platform's secure state directory)", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_JWT_ACCESS_TTL{ make_appoption("jwt-access-ttl", "access-token lifetime in minutes", boost::program_options::value<std::uint32_t>()->default_value(15)) };
		AppOptionPtr OPTION_BOOTSTRAP_ADMIN{ make_appoption("bootstrap-admin", "create this administrator at startup when auth-mode is enabled and no users exist (password from --bootstrap-admin-password-file or AQUALINK_BOOTSTRAP_ADMIN_PASSWORD)", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_BOOTSTRAP_PASSWORD_FILE{ make_appoption("bootstrap-admin-password-file", "file whose first line is the bootstrap administrator's password", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_PROXY_TRUSTED_CIDR{ make_appoption("auth-proxy-trusted-cidr", "address block of a trusted reverse proxy, such as 10.0.0.5/32 (repeatable); X-Forwarded-For is honoured only from these", boost::program_options::value<std::vector<std::string>>()->composing()) };
		AppOptionPtr OPTION_PROVIDER_PROXY{ make_appoption("auth-provider-proxy", "sign users in from the identity headers of a trusted reverse proxy (requires --auth-mode enabled and --auth-proxy-trusted-cidr)", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_PROXY_USER_HEADER{ make_appoption("auth-proxy-header", "header holding the username", boost::program_options::value<std::string>()->default_value("Remote-User")) };
		AppOptionPtr OPTION_PROXY_ID_HEADER{ make_appoption("auth-proxy-id-header", "header holding a stable user id (default: the username is the id)", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_PROXY_GROUPS_HEADER{ make_appoption("auth-proxy-groups-header", "header holding the user's groups at the provider", boost::program_options::value<std::string>()->default_value("Remote-Groups")) };
		AppOptionPtr OPTION_PROXY_GROUP_SEPARATOR{ make_appoption("auth-proxy-group-separator", "single character between groups in the groups header", boost::program_options::value<std::string>()->default_value(",")) };
		AppOptionPtr OPTION_PROXY_GROUP_MAP{ make_appoption("auth-proxy-group-map", "map a provider group to an app group, as provider-group=App Group (repeatable); unmapped groups grant nothing", boost::program_options::value<std::vector<std::string>>()->composing()) };
		AppOptionPtr OPTION_PROXY_DEFAULT_GROUP{ make_appoption("auth-proxy-default-group", "app group given to every user signed in by the proxy (default: none)", boost::program_options::value<std::string>()) };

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
			OPTION_PROXY_DEFAULT_GROUP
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
