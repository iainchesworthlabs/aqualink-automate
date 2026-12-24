#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "auth/user_store.h"
#include "http/server/server_types.h"

namespace AqualinkAutomate::Auth
{

	//=========================================================================
	// Proxy identity — reads the user a trusted reverse proxy has signed in
	// from the request headers it adds (docs/auth-redesign.md §6, Slice 5).
	//
	// This only PARSES.  The headers prove nothing by themselves: the caller
	// must first confirm that the connecting peer is a trusted proxy
	// (Routing::CurrentPeerIsTrustedProxy).
	//=========================================================================

	struct ProxyIdentityConfig
	{
		std::string UserHeader{ "Remote-User" };

		// Header holding a stable id at the provider.  Empty: the username is the
		// id, so renaming a user at the provider creates a new account here.
		std::string IdHeader{};

		std::string GroupsHeader{ "Remote-Groups" };
		char GroupSeparator{ ',' };

		// Provider group -> app group.  A provider group that is not listed grants
		// nothing, whatever its name.
		std::vector<std::pair<std::string, std::string>> GroupMap{};

		// App group for every proxy user.  Empty: none.
		std::string DefaultGroup{};
	};

	// What a provider told us about a user, with groups already mapped to app
	// groups.
	struct ExternalProfile
	{
		ExternalIdentity Identity{};
		std::string Username{};
		std::vector<std::string> Groups{};
	};

	// std::nullopt when the user is missing, over-long, or sent more than once (a
	// proxy that adds its header without removing the client's copy).
	std::optional<ExternalProfile> ReadProxyIdentity(const HTTP::Request& req, const ProxyIdentityConfig& config);

}
// namespace AqualinkAutomate::Auth
