#include <system_error>

#include "application/secure_runtime_paths.h"
#include "auth/auth_state_directory.h"

namespace AqualinkAutomate::Auth
{

	namespace
	{
		constexpr std::string_view AUTH_FOLDER{ "auth" };
	}
	// unnamed namespace

	std::filesystem::path PrepareAuthStateDirectory(std::string_view configured)
	{
		if (!configured.empty())
		{
			std::filesystem::path directory{ configured };
			Application::PrepareSecureDirectory(directory);
			return directory;
		}

		for (const auto& candidate : Application::SecureRuntimeStateDirectories())
		{
			if (auto directory = candidate / AUTH_FOLDER; Application::PrepareSecureDirectory(directory))
			{
				return directory;
			}
		}

		return {};
	}

	std::filesystem::path FindAuthStateDirectory(std::string_view configured)
	{
		std::error_code ignored;

		if (!configured.empty())
		{
			std::filesystem::path directory{ configured };
			return std::filesystem::is_directory(directory, ignored) ? directory : std::filesystem::path{};
		}

		for (const auto& candidate : Application::SecureRuntimeStateDirectories())
		{
			if (auto directory = candidate / AUTH_FOLDER; std::filesystem::is_directory(directory, ignored))
			{
				return directory;
			}
		}

		return {};
	}

}
// namespace AqualinkAutomate::Auth
