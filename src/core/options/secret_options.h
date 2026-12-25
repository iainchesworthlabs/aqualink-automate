#pragma once

#include <algorithm>
#include <array>
#include <string_view>

namespace AqualinkAutomate::Options
{

	// Options whose VALUE is a credential. Anything that copies option values out of
	// the process (backups, diagnostics) must leave these out or protect them. A unit
	// test fails when a new option has a credential-like name and is not listed here.
	inline constexpr std::array SECRET_OPTIONS{
		std::string_view{ "alert-webhook-url" },   // Webhook URLs commonly embed a token.
		std::string_view{ "api-auth-token" },
		std::string_view{ "jandy-nav-password" },
		std::string_view{ "matter-passcode" },
		std::string_view{ "mqtt-password" }
	};

	constexpr bool IsSecretOption(std::string_view long_name)
	{
		return std::ranges::find(SECRET_OPTIONS, long_name) != SECRET_OPTIONS.end();
	}

}
// namespace AqualinkAutomate::Options
