#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace AqualinkAutomate::Utility
{

	enum class FileAccess
	{
		Default,    // Permissions follow the process umask.
		OwnerOnly   // Restricted to the owner BEFORE any content is written.
	};

	//=========================================================================
	// Replace `target` with `contents` through a sibling "<target>.tmp".
	//
	// The temporary file is renamed over the target only after every byte has
	// been accepted by the OS, so a failed write (for example, a full disk)
	// leaves the previous file untouched. On failure the temporary file is
	// removed and the returned error describes the problem.
	//
	// This does not flush the OS cache: it protects against failed writes and
	// process crashes, not against a power cut immediately after the rename.
	//=========================================================================
	std::expected<void, std::string> WriteFileAtomically(const std::filesystem::path& target, std::string_view contents, FileAccess access = FileAccess::Default);

	//=========================================================================
	// Copy a file that could not be loaded to "<file>.damaged", so that the next
	// save does not destroy the only copy. An earlier ".damaged" copy is
	// replaced. Returns the path of the copy, or nullopt if it could not be made.
	//=========================================================================
	std::optional<std::filesystem::path> PreserveDamagedFile(const std::filesystem::path& file);

}
// namespace AqualinkAutomate::Utility
