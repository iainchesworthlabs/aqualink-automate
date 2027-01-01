#include <array>
#include <source_location>
#include <stdexcept>

#include <sodium.h>

#include "auth/password_hasher.h"
#include "exceptions/exception_auth_storeerror.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::Auth
{

	namespace
	{
		void EnsureSodiumInitialised()
		{
			// sodium_init() is idempotent (returns 1 when already initialised)
			// and thread-safe; only a negative return is a failure.
			static const int result = sodium_init();

			if (result < 0)
			{
				throw Exceptions::Auth_StoreError("libsodium initialisation failed");
			}
		}
	}
	// anonymous namespace

	PasswordHasher::Params PasswordHasher::TestParams()
	{
		return Params{ .OpsLimit = crypto_pwhash_OPSLIMIT_MIN, .MemLimit = crypto_pwhash_MEMLIMIT_MIN };
	}

	std::string PasswordHasher::Hash(std::string_view password, const Params& params)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("PasswordHasher::Hash", std::source_location::current());

		EnsureSodiumInitialised();

		const auto ops = (0 != params.OpsLimit) ? params.OpsLimit : crypto_pwhash_OPSLIMIT_INTERACTIVE;
		const auto mem = (0 != params.MemLimit) ? params.MemLimit : crypto_pwhash_MEMLIMIT_INTERACTIVE;

		std::array<char, crypto_pwhash_STRBYTES> encoded;

		if (0 != crypto_pwhash_str(encoded.data(), password.data(), password.size(), ops, mem))
		{
			throw Exceptions::Auth_StoreError("argon2id password hashing failed (out of memory?)");
		}

		return std::string{ encoded.data() };
	}

	bool PasswordHasher::Verify(std::string_view password, std::string_view stored_hash)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("PasswordHasher::Verify", std::source_location::current());

		EnsureSodiumInitialised();

		// crypto_pwhash_str_verify needs the NUL-terminated encoded form.
		const std::string encoded{ stored_hash };

		return 0 == crypto_pwhash_str_verify(encoded.c_str(), password.data(), password.size());
	}

}
// namespace AqualinkAutomate::Auth
