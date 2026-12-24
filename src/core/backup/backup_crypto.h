#pragma once

#include <expected>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "backup/backup_error.h"

namespace AqualinkAutomate::Backup
{

	//=========================================================================
	// Passphrase encryption for backups that contain secrets.
	//
	// The key is derived with argon2id and the payload is sealed with
	// XChaCha20-Poly1305 (libsodium), so a wrong passphrase and a modified file
	// are both detected. The derivation cost travels with the file; Decrypt()
	// refuses costs far above what Encrypt() writes, because the file is
	// untrusted until it has been authenticated.
	//
	// Encrypt() returns the envelope fields: "encryption" (parameters) and
	// "payload" (base64).
	//=========================================================================
	std::expected<nlohmann::json, BackupError> Encrypt(std::string_view plaintext, std::string_view passphrase);

	std::expected<std::string, BackupError> Decrypt(const nlohmann::json& envelope, std::string_view passphrase);

}
// namespace AqualinkAutomate::Backup
