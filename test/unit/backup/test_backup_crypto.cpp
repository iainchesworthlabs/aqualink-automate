#include <string>

#include <boost/test/unit_test.hpp>

#include "backup/backup_crypto.h"

using namespace AqualinkAutomate;

namespace
{
	constexpr std::string_view PASSPHRASE{ "correct horse battery" };
}
// unnamed namespace

BOOST_AUTO_TEST_SUITE(TestSuite_BackupCrypto)

BOOST_AUTO_TEST_CASE(RoundTrip_ReturnsThePlaintext_AndHidesIt)
{
	const std::string plaintext{ "a secret with \0 a zero byte", 27 };
	const auto envelope = Backup::Encrypt(plaintext, PASSPHRASE);
	BOOST_REQUIRE(envelope.has_value());
	BOOST_CHECK(std::string::npos == envelope->dump().find("secret"));

	const auto decrypted = Backup::Decrypt(*envelope, PASSPHRASE);
	BOOST_REQUIRE(decrypted.has_value());
	BOOST_CHECK(plaintext == *decrypted);
}

BOOST_AUTO_TEST_CASE(WrongPassphrase_AndChangedPayload_AreRejected)
{
	auto envelope = Backup::Encrypt("contents", PASSPHRASE);
	BOOST_REQUIRE(envelope.has_value());

	const auto wrong = Backup::Decrypt(*envelope, "another passphrase");
	BOOST_REQUIRE(!wrong.has_value());
	BOOST_CHECK_EQUAL(wrong.error().Code, "backup_wrong_passphrase");

	auto payload = (*envelope)["payload"].get<std::string>();
	payload[0] = ('A' == payload[0]) ? 'B' : 'A';
	(*envelope)["payload"] = payload;
	const auto changed = Backup::Decrypt(*envelope, PASSPHRASE);
	BOOST_REQUIRE(!changed.has_value());
	BOOST_CHECK_EQUAL(changed.error().Code, "backup_wrong_passphrase");
}

BOOST_AUTO_TEST_CASE(MalformedEnvelopes_AreRejectedWithoutDerivingAKey)
{
	const auto good = Backup::Encrypt("contents", PASSPHRASE);
	BOOST_REQUIRE(good.has_value());

	const auto rejects = [&good](auto&& change)
	{
		auto envelope = *good;
		change(envelope);
		const auto result = Backup::Decrypt(envelope, PASSPHRASE);
		BOOST_REQUIRE(!result.has_value());
		BOOST_CHECK_EQUAL(result.error().Code, "backup_invalid");
	};

	rejects([](auto& e) { e = nlohmann::json::array(); });
	rejects([](auto& e) { e.erase("encryption"); });
	rejects([](auto& e) { e.erase("payload"); });
	rejects([](auto& e) { e["payload"] = "not base64 !"; });
	rejects([](auto& e) { e["payload"] = "AAAA"; });                      // Shorter than the authentication tag.
	rejects([](auto& e) { e["encryption"]["salt"] = "AAAA"; });
	rejects([](auto& e) { e["encryption"]["nonce"] = 5; });
	rejects([](auto& e) { e["encryption"]["cipher"] = "none"; });
	rejects([](auto& e) { e["encryption"]["ops"] = "4"; });
	rejects([](auto& e) { e["encryption"]["ops"] = 1000000u; });          // Would take hours.
	rejects([](auto& e) { e["encryption"]["memory_bytes"] = 1ULL << 40; });
	rejects([](auto& e) { e["encryption"]["memory_bytes"] = 0u; });
}

BOOST_AUTO_TEST_SUITE_END()
