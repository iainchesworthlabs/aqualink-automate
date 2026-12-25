#include <array>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string_view>

#include <openssl/sha.h>

#include "auth/auth_store_file.h"
#include "exceptions/exception_auth_storeerror.h"
#include "utility/atomic_file.h"

namespace AqualinkAutomate::Auth
{

	std::optional<nlohmann::json> LoadAuthStoreFile(const std::filesystem::path& file)
	{
		namespace fs = std::filesystem;

		if (!fs::exists(file))
		{
			return std::nullopt;
		}

		std::ifstream stream(file);
		nlohmann::json document;

		try
		{
			document = nlohmann::json::parse(stream);
		}
		catch (const nlohmann::json::parse_error& ex)
		{
			throw Exceptions::Auth_StoreError(std::format("Auth store {} is unreadable ({}); refusing to continue with partial identity data", file.string(), ex.what()));
		}

		if (const auto schema_version = document.value("schema_version", std::uint32_t{ 0 }); schema_version != AUTH_STORE_SCHEMA_VERSION)
		{
			// The migration hook: when the schema evolves, migrate here (and only
			// here) before returning.  An UNKNOWN (newer) version is fatal — a
			// downgrade must not silently discard fields it does not understand.
			throw Exceptions::Auth_StoreError(std::format("Auth store {} has schema version {} (expected {})", file.string(), schema_version, AUTH_STORE_SCHEMA_VERSION));
		}

		return document;
	}

	void SaveAuthStoreFile(const std::filesystem::path& file, nlohmann::json document)
	{
		document["schema_version"] = AUTH_STORE_SCHEMA_VERSION;

		if (const auto written = Utility::WriteFileAtomically(file, document.dump(2), Utility::FileAccess::OwnerOnly); !written.has_value())
		{
			throw Exceptions::Auth_StoreError(std::format("Could not write auth store: {}", written.error()));
		}
	}

	std::string Sha256Hex(std::string_view data)
	{
		static constexpr std::string_view HEX_DIGITS = "0123456789abcdef";

		std::array<std::uint8_t, SHA256_DIGEST_LENGTH> digest;
		SHA256(reinterpret_cast<const std::uint8_t*>(data.data()), data.size(), digest.data());

		std::string hex;
		hex.reserve(digest.size() * 2);

		for (const auto byte : digest)
		{
			hex.push_back(HEX_DIGITS[byte >> 4]);
			hex.push_back(HEX_DIGITS[byte & 0x0F]);
		}

		return hex;
	}

}
// namespace AqualinkAutomate::Auth
