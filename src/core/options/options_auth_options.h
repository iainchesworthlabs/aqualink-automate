#pragma once

#include <cstdint>
#include <expected>
#include <string>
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

		const std::vector<AppOptionPtr> AuthOptionsCollection
		{
			OPTION_AUTH_MODE,
			OPTION_AUTH_STATE_DIR,
			OPTION_JWT_ACCESS_TTL,
			OPTION_BOOTSTRAP_ADMIN,
			OPTION_BOOTSTRAP_PASSWORD_FILE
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
