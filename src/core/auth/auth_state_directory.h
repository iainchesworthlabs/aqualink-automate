#pragma once

#include <filesystem>
#include <string_view>

namespace AqualinkAutomate::Auth
{

	// The directory holding the authentication stores: `configured` when it is set
	// (--auth-state-dir), otherwise the first usable "auth" folder in the platform's
	// secure state directories. Creates and hardens the directory. Returns an empty
	// path when none is usable.
	std::filesystem::path PrepareAuthStateDirectory(std::string_view configured);

	// As above, but only finds a directory that already exists; creates nothing.
	std::filesystem::path FindAuthStateDirectory(std::string_view configured);

}
// namespace AqualinkAutomate::Auth
