#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "auth/user_store.h"

namespace AqualinkAutomate::Auth
{

	// What an identity provider told us about a user, with groups already mapped
	// to app groups.
	struct ExternalProfile
	{
		ExternalIdentity Identity{};
		std::string Username{};
		std::vector<std::string> Groups{};
	};

	// How a provider's groups become app groups.
	struct GroupMapping
	{
		// Provider group -> app group.  A provider group that is not listed grants
		// nothing, whatever its name.
		std::vector<std::pair<std::string, std::string>> Map{};

		// App group for every user of the provider.  Empty: none.
		std::string DefaultGroup{};

		// The app groups for one user, without duplicates.
		std::vector<std::string> Apply(const std::vector<std::string_view>& provider_groups) const;
	};

}
// namespace AqualinkAutomate::Auth
