#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include <sodium.h>

#include "backup/backup_crypto.h"

namespace AqualinkAutomate::Backup
{

	namespace
	{
		constexpr std::string_view KDF_NAME{ "argon2id13" };
		constexpr std::string_view CIPHER_NAME{ "xchacha20poly1305-ietf" };
		constexpr std::string_view ASSOCIATED_DATA{ "aqualink-automate-backup" };

		// 64 MiB keeps a backup possible on a small Raspberry Pi.
		constexpr unsigned long long KDF_OPS{ 4 };
		constexpr std::size_t KDF_MEMORY_BYTES{ 64ULL * 1024 * 1024 };
		constexpr unsigned long long MAX_KDF_OPS{ 10 };
		constexpr std::size_t MAX_KDF_MEMORY_BYTES{ 256ULL * 1024 * 1024 };

		using Bytes = std::vector<unsigned char>;
		using Key = std::array<unsigned char, crypto_aead_xchacha20poly1305_ietf_KEYBYTES>;

		bool SodiumReady()
		{
			static const bool ready = (0 <= sodium_init());
			return ready;
		}

		std::string ToBase64(const Bytes& data)
		{
			std::string text(sodium_base64_ENCODED_LEN(data.size(), sodium_base64_VARIANT_ORIGINAL), '\0');
			sodium_bin2base64(text.data(), text.size(), data.data(), data.size(), sodium_base64_VARIANT_ORIGINAL);
			text.pop_back();  // The terminating NUL that libsodium counts.
			return text;
		}

		std::optional<Bytes> FromBase64(const nlohmann::json& object, const char* key)
		{
			if (!object.is_object() || !object.contains(key) || !object[key].is_string())
			{
				return std::nullopt;
			}

			const auto& text = object[key].get_ref<const std::string&>();
			Bytes data(text.size());
			std::size_t length{ 0 };
			const char* end{ nullptr };

			if (0 != sodium_base642bin(data.data(), data.size(), text.data(), text.size(), nullptr, &length, &end, sodium_base64_VARIANT_ORIGINAL)
				|| (text.data() + text.size()) != end)
			{
				return std::nullopt;
			}

			data.resize(length);
			return data;
		}

		bool DeriveKey(Key& key, std::string_view passphrase, const Bytes& salt, unsigned long long ops, std::size_t memory)
		{
			return 0 == crypto_pwhash(key.data(), key.size(), passphrase.data(), passphrase.size(), salt.data(), ops, memory, crypto_pwhash_ALG_ARGON2ID13);
		}

		const unsigned char* AssociatedData()
		{
			return reinterpret_cast<const unsigned char*>(ASSOCIATED_DATA.data());
		}

		std::unexpected<BackupError> KeyFailure()
		{
			return std::unexpected(BackupError{ "backup_crypto_failed", "the encryption key could not be derived (is there enough free memory?)" });
		}

		std::unexpected<BackupError> Malformed()
		{
			return std::unexpected(BackupError{ "backup_invalid", "the encrypted backup is damaged or incomplete" });
		}
	}
	// unnamed namespace

	std::expected<nlohmann::json, BackupError> Encrypt(std::string_view plaintext, std::string_view passphrase)
	{
		if (!SodiumReady())
		{
			return KeyFailure();
		}

		Bytes salt(crypto_pwhash_SALTBYTES);
		Bytes nonce(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
		randombytes_buf(salt.data(), salt.size());
		randombytes_buf(nonce.data(), nonce.size());

		Key key{};
		if (!DeriveKey(key, passphrase, salt, KDF_OPS, KDF_MEMORY_BYTES))
		{
			return KeyFailure();
		}

		Bytes sealed(plaintext.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES);
		unsigned long long sealed_length{ 0 };
		crypto_aead_xchacha20poly1305_ietf_encrypt(
			sealed.data(), &sealed_length,
			reinterpret_cast<const unsigned char*>(plaintext.data()), plaintext.size(),
			AssociatedData(), ASSOCIATED_DATA.size(),
			nullptr, nonce.data(), key.data());
		sodium_memzero(key.data(), key.size());
		sealed.resize(static_cast<std::size_t>(sealed_length));

		nlohmann::json envelope;
		envelope["encryption"] = {
			{ "kdf", KDF_NAME },
			{ "ops", KDF_OPS },
			{ "memory_bytes", KDF_MEMORY_BYTES },
			{ "salt", ToBase64(salt) },
			{ "cipher", CIPHER_NAME },
			{ "nonce", ToBase64(nonce) }
		};
		envelope["payload"] = ToBase64(sealed);
		return envelope;
	}

	std::expected<std::string, BackupError> Decrypt(const nlohmann::json& envelope, std::string_view passphrase)
	{
		if (!SodiumReady())
		{
			return KeyFailure();
		}

		if (!envelope.is_object() || !envelope.contains("encryption") || !envelope["encryption"].is_object())
		{
			return Malformed();
		}

		const auto& parameters = envelope["encryption"];
		const auto salt = FromBase64(parameters, "salt");
		const auto nonce = FromBase64(parameters, "nonce");
		const auto sealed = FromBase64(envelope, "payload");
		const auto is_text = [&parameters](const char* key, std::string_view expected)
		{
			return parameters.contains(key) && parameters[key].is_string() && (parameters[key].get_ref<const std::string&>() == expected);
		};
		const auto is_count = [&parameters](const char* key)
		{
			return parameters.contains(key) && parameters[key].is_number_unsigned();
		};

		if (!salt || (crypto_pwhash_SALTBYTES != salt->size())
			|| !nonce || (crypto_aead_xchacha20poly1305_ietf_NPUBBYTES != nonce->size())
			|| !sealed || (sealed->size() < crypto_aead_xchacha20poly1305_ietf_ABYTES)
			|| !is_text("kdf", KDF_NAME) || !is_text("cipher", CIPHER_NAME)
			|| !is_count("ops") || !is_count("memory_bytes"))
		{
			return Malformed();
		}

		const auto ops = parameters["ops"].get<std::uint64_t>();
		const auto memory = parameters["memory_bytes"].get<std::uint64_t>();

		if ((ops < crypto_pwhash_OPSLIMIT_MIN) || (ops > MAX_KDF_OPS) || (memory < crypto_pwhash_MEMLIMIT_MIN) || (memory > MAX_KDF_MEMORY_BYTES))
		{
			return Malformed();
		}

		Key key{};
		if (!DeriveKey(key, passphrase, *salt, ops, static_cast<std::size_t>(memory)))
		{
			return KeyFailure();
		}

		std::string plaintext(sealed->size() - crypto_aead_xchacha20poly1305_ietf_ABYTES, '\0');
		unsigned long long plaintext_length{ 0 };
		const auto result = crypto_aead_xchacha20poly1305_ietf_decrypt(
			reinterpret_cast<unsigned char*>(plaintext.data()), &plaintext_length, nullptr,
			sealed->data(), sealed->size(),
			AssociatedData(), ASSOCIATED_DATA.size(),
			nonce->data(), key.data());
		sodium_memzero(key.data(), key.size());

		if (0 != result)
		{
			return std::unexpected(BackupError{ "backup_wrong_passphrase", "the passphrase is wrong, or the backup was changed" });
		}

		plaintext.resize(static_cast<std::size_t>(plaintext_length));
		return plaintext;
	}

}
// namespace AqualinkAutomate::Backup
