#include <format>
#include <fstream>
#include <system_error>

#include "utility/atomic_file.h"

namespace AqualinkAutomate::Utility
{

	namespace
	{
		std::unexpected<std::string> FailAndRemove(const std::filesystem::path& temp_file, std::string message)
		{
			std::error_code ignored;
			std::filesystem::remove(temp_file, ignored);
			return std::unexpected(std::move(message));
		}
	}
	// unnamed namespace

	std::expected<void, std::string> WriteFileAtomically(const std::filesystem::path& target, std::string_view contents, FileAccess access)
	{
		namespace fs = std::filesystem;

		const auto temp_file = fs::path{ target }.concat(".tmp");

		{
			std::ofstream stream(temp_file, std::ios::binary | std::ios::trunc);

			if (!stream.is_open())
			{
				return std::unexpected(std::format("could not open {} for writing", temp_file.string()));
			}

			if (FileAccess::OwnerOnly == access)
			{
				// Best effort: Windows and some network file systems do not support
				// POSIX modes; there the directory's own protection applies.
				std::error_code permissions_ec;
				fs::permissions(temp_file, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, permissions_ec);
			}

			stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
			stream.close();  // Flushes; a short write surfaces here as failbit.

			if (stream.fail())
			{
				return FailAndRemove(temp_file, std::format("could not write all of {}", temp_file.string()));
			}
		}

		std::error_code rename_ec;
		fs::rename(temp_file, target, rename_ec);

		if (rename_ec)
		{
			return FailAndRemove(temp_file, std::format("could not replace {}: {}", target.string(), rename_ec.message()));
		}

		return {};
	}

	std::optional<std::filesystem::path> PreserveDamagedFile(const std::filesystem::path& file)
	{
		namespace fs = std::filesystem;

		const auto copy = fs::path{ file }.concat(".damaged");

		std::error_code copy_ec;
		fs::copy_file(file, copy, fs::copy_options::overwrite_existing, copy_ec);

		if (copy_ec)
		{
			return std::nullopt;
		}

		return copy;
	}

}
// namespace AqualinkAutomate::Utility
