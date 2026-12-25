#include <format>

#include <boost/asio/ip/network_v4.hpp>
#include <boost/asio/ip/network_v6.hpp>
#include <boost/program_options/value_semantic.hpp>
#include <boost/url/parse.hpp>

#include "exceptions/exception_optionparsingfailed.h"
#include "http/client/http_fetch.h"
#include "logging/logging.h"
#include "options/options_auth_options.h"
#include "utility/get_terminal_column_width.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Options::Auth
{

	namespace
	{
		// Refuses a zero-length prefix: it would let anyone name themselves.
		bool IsUsableTrustedCidr(const std::string& cidr)
		{
			boost::system::error_code ec;

			if (const auto network = boost::asio::ip::make_network_v4(cidr, ec); !ec)
			{
				return network.prefix_length() > 0;
			}

			const auto network = boost::asio::ip::make_network_v6(cidr, ec);
			return !ec && (network.prefix_length() > 0);
		}

		std::pair<std::string, std::string> ParseGroupMapping(std::string_view option, const std::string& text)
		{
			// The LAST '=' splits, because a directory group name can contain one
			// ("cn=pool,ou=groups=Pool Owners").
			const auto split = text.rfind('=');

			if ((std::string::npos == split) || (0 == split) || (text.size() == split + 1))
			{
				throw Exceptions::OptionParsingFailed(std::format("Invalid --{} value '{}': expected provider-group=App Group", option, text));
			}

			return { text.substr(0, split), text.substr(split + 1) };
		}
	}
	// anonymous namespace

	boost::program_options::options_description OptionsProcessor::Options() const
	{
		boost::program_options::options_description options(SettingsType::AreaName(), Utility::get_terminal_column_width());

		LogDebug(Channel::Options, std::format("Adding {} options from the {} set", AuthOptionsCollection.size(), SettingsType::AreaName()));
		for (auto& option : AuthOptionsCollection)
		{
			options.add((*option)());
		}

		return options;
	}

	void OptionsProcessor::Validate(const boost::program_options::variables_map& /*vm*/) const
	{
		// Value-level checks need mutable variables_map access (AppOption::As)
		// and therefore live in Process() below; there is nothing to
		// cross-validate between these options.
	}

	std::expected<OptionsProcessor::SettingsType, ErrorCodes::Options_ErrorCodes> OptionsProcessor::Process(boost::program_options::variables_map& vm) const
	{
		SettingsType settings;

		if (OPTION_AUTH_MODE->IsPresent(vm))
		{
			const auto mode = OPTION_AUTH_MODE->As<std::string>(vm);

			if (("disabled" != mode) && ("enabled" != mode))
			{
				throw Exceptions::OptionParsingFailed(std::format("Invalid --auth-mode value '{}': expected 'disabled' or 'enabled'", mode));
			}

			settings.auth_mode_enabled = ("enabled" == mode);
		}

		if (OPTION_JWT_ACCESS_TTL->IsPresent(vm) && (0 == OPTION_JWT_ACCESS_TTL->As<std::uint32_t>(vm)))
		{
			throw Exceptions::OptionParsingFailed("Invalid --jwt-access-ttl value: must be at least 1 minute");
		}

		if (OPTION_AUTH_STATE_DIR->IsPresent(vm))
		{
			settings.auth_state_dir = OPTION_AUTH_STATE_DIR->As<std::string>(vm);
		}

		if (OPTION_JWT_ACCESS_TTL->IsPresent(vm))
		{
			settings.jwt_access_ttl_minutes = OPTION_JWT_ACCESS_TTL->As<std::uint32_t>(vm);
		}

		if (OPTION_BOOTSTRAP_ADMIN->IsPresent(vm))
		{
			settings.bootstrap_admin_username = OPTION_BOOTSTRAP_ADMIN->As<std::string>(vm);
		}

		if (OPTION_BOOTSTRAP_PASSWORD_FILE->IsPresent(vm))
		{
			settings.bootstrap_admin_password_file = OPTION_BOOTSTRAP_PASSWORD_FILE->As<std::string>(vm);
		}

		if (OPTION_PROXY_TRUSTED_CIDR->IsPresent(vm))
		{
			settings.proxy_trusted_cidrs = OPTION_PROXY_TRUSTED_CIDR->As<std::vector<std::string>>(vm);

			for (const auto& cidr : settings.proxy_trusted_cidrs)
			{
				if (!IsUsableTrustedCidr(cidr))
				{
					throw Exceptions::OptionParsingFailed(std::format("Invalid --auth-proxy-trusted-cidr value '{}': expected an address block such as 10.0.0.5/32, with a prefix length above 0", cidr));
				}
			}
		}

		if (OPTION_PROVIDER_PROXY->IsPresent(vm))
		{
			settings.auth_provider_proxy = OPTION_PROVIDER_PROXY->As<bool>(vm);
		}

		if (settings.auth_provider_proxy && (!settings.auth_mode_enabled || settings.proxy_trusted_cidrs.empty()))
		{
			throw Exceptions::OptionParsingFailed("--auth-provider-proxy requires --auth-mode enabled and at least one --auth-proxy-trusted-cidr");
		}

		if (OPTION_PROXY_USER_HEADER->IsPresent(vm))
		{
			settings.proxy_user_header = OPTION_PROXY_USER_HEADER->As<std::string>(vm);
		}

		if (settings.proxy_user_header.empty())
		{
			throw Exceptions::OptionParsingFailed("Invalid --auth-proxy-header value: a header name is required");
		}

		if (OPTION_PROXY_ID_HEADER->IsPresent(vm))
		{
			settings.proxy_id_header = OPTION_PROXY_ID_HEADER->As<std::string>(vm);
		}

		if (OPTION_PROXY_GROUPS_HEADER->IsPresent(vm))
		{
			settings.proxy_groups_header = OPTION_PROXY_GROUPS_HEADER->As<std::string>(vm);
		}

		if (OPTION_PROXY_GROUP_SEPARATOR->IsPresent(vm))
		{
			const auto separator = OPTION_PROXY_GROUP_SEPARATOR->As<std::string>(vm);

			if (1 != separator.size())
			{
				throw Exceptions::OptionParsingFailed(std::format("Invalid --auth-proxy-group-separator value '{}': expected one character", separator));
			}

			settings.proxy_group_separator = separator.front();
		}

		if (OPTION_PROXY_GROUP_MAP->IsPresent(vm))
		{
			for (const auto& mapping : OPTION_PROXY_GROUP_MAP->As<std::vector<std::string>>(vm))
			{
				settings.proxy_group_map.push_back(ParseGroupMapping("auth-proxy-group-map", mapping));
			}
		}

		if (OPTION_PROXY_DEFAULT_GROUP->IsPresent(vm))
		{
			settings.proxy_default_group = OPTION_PROXY_DEFAULT_GROUP->As<std::string>(vm);
		}

		if (OPTION_PROVIDER_OIDC->IsPresent(vm))
		{
			settings.auth_provider_oidc = OPTION_PROVIDER_OIDC->As<bool>(vm);
		}

		for (const auto& [option, field] : {
			std::pair{ &OPTION_OIDC_ISSUER, &settings.oidc_issuer },
			std::pair{ &OPTION_OIDC_CLIENT_ID, &settings.oidc_client_id },
			std::pair{ &OPTION_OIDC_CLIENT_SECRET_FILE, &settings.oidc_client_secret_file },
			std::pair{ &OPTION_OIDC_REDIRECT_URI, &settings.oidc_redirect_uri },
			std::pair{ &OPTION_OIDC_SCOPES, &settings.oidc_scopes },
			std::pair{ &OPTION_OIDC_USERNAME_CLAIM, &settings.oidc_username_claim },
			std::pair{ &OPTION_OIDC_GROUPS_CLAIM, &settings.oidc_groups_claim },
			std::pair{ &OPTION_OIDC_DEFAULT_GROUP, &settings.oidc_default_group },
			std::pair{ &OPTION_OIDC_CA_FILE, &settings.oidc_ca_file } })
		{
			if ((*option)->IsPresent(vm))
			{
				*field = (*option)->As<std::string>(vm);
			}
		}

		if (OPTION_OIDC_GROUP_MAP->IsPresent(vm))
		{
			for (const auto& mapping : OPTION_OIDC_GROUP_MAP->As<std::vector<std::string>>(vm))
			{
				settings.oidc_group_map.push_back(ParseGroupMapping("oidc-group-map", mapping));
			}
		}

		if (settings.auth_provider_oidc)
		{
			if (!settings.auth_mode_enabled || settings.oidc_issuer.empty() || settings.oidc_client_id.empty() || settings.oidc_redirect_uri.empty())
			{
				throw Exceptions::OptionParsingFailed("--auth-provider-oidc requires --auth-mode enabled, --oidc-issuer, --oidc-client-id and --oidc-redirect-uri");
			}

			if (!HTTP::Client::IsConfidentialUrl(settings.oidc_issuer))
			{
				throw Exceptions::OptionParsingFailed(std::format("Invalid --oidc-issuer value '{}': an https URL is required (http is accepted for this machine only)", settings.oidc_issuer));
			}

			// The provider decides which redirect addresses it accepts, so plain http
			// on a home network is left to it.
			if (const auto redirect = boost::urls::parse_absolute_uri(settings.oidc_redirect_uri); !redirect || redirect->encoded_host().empty())
			{
				throw Exceptions::OptionParsingFailed(std::format("Invalid --oidc-redirect-uri value '{}': expected a full address such as https://pool.example.com/", settings.oidc_redirect_uri));
			}

			if (!(" " + settings.oidc_scopes + " ").contains(" openid "))
			{
				throw Exceptions::OptionParsingFailed("Invalid --oidc-scopes value: it must include openid");
			}
		}

		return settings;
	}

}
// namespace AqualinkAutomate::Options::Auth
