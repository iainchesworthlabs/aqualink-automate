#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <system_error>

#include "certificates/certificate_management.h"

namespace fs = std::filesystem;
using namespace AqualinkAutomate;

//=============================================================================
// Generated TLS material on POSIX: owner-only permission bits and symlinks.
// CMake adds this file for Linux and macOS only. The tests that apply to every
// platform are in test_certificate_generation.cpp.
//=============================================================================

namespace
{
	void CheckKeyIsOwnerOnly(const fs::path& key)
	{
		// The private key must not be group/world readable (0600).
		const auto perms = fs::status(key).permissions();
		BOOST_CHECK((perms & fs::perms::group_read) == fs::perms::none);
		BOOST_CHECK((perms & fs::perms::others_read) == fs::perms::none);
		BOOST_CHECK((perms & fs::perms::others_write) == fs::perms::none);
	}

	void CheckDirectoryIsOwnerOnly(const fs::path& dir)
	{
		// The directory holding the private key must also be owner-only (0700) so that
		// on a world-writable temp-directory fallback no other local user can read the
		// key or pre-seed material for the reuse-on-restart path to trust.
		const auto perms = fs::status(dir).permissions();
		BOOST_CHECK((perms & fs::perms::group_all) == fs::perms::none);
		BOOST_CHECK((perms & fs::perms::others_all) == fs::perms::none);
	}
}

BOOST_AUTO_TEST_SUITE(TestSuite_CertificateGeneration_Posix)

BOOST_AUTO_TEST_CASE(GenerateSelfSigned_RestrictsKeyAndDirectoryToTheOwner)
{
	const fs::path dir = fs::temp_directory_path() / "aqualink_certgen_perms_test";
	std::error_code rm;
	fs::remove_all(dir, rm);

	const fs::path key = dir / "key.pem";
	BOOST_REQUIRE(Certificates::GenerateSelfSignedCertificate(dir / "cert.pem", key));

	CheckKeyIsOwnerOnly(key);
	CheckDirectoryIsOwnerOnly(dir);

	fs::remove_all(dir, rm);
}

BOOST_AUTO_TEST_CASE(SecureFallback_RestrictsKeyAndDirectoryToTheOwner)
{
	const fs::path base = fs::temp_directory_path() / "aqualink_certfb_perms";
	std::error_code rm;
	fs::remove_all(base, rm);
	fs::create_directories(base, rm);

	const auto resolved = Certificates::Detail::GenerateOrReuseInSecureDirectories({ base });
	BOOST_REQUIRE(resolved.has_value());

	CheckKeyIsOwnerOnly(resolved->private_key);
	CheckDirectoryIsOwnerOnly(base / "ssl");

	fs::remove_all(base, rm);
}

BOOST_AUTO_TEST_CASE(SecureFallback_RejectsSymlinkedDirectory)
{
	// A symlink planted at the "ssl" leaf must be refused (lstat, not followed).
	const fs::path base = fs::temp_directory_path() / "aqualink_certfb_symlink";
	std::error_code rm;
	fs::remove_all(base, rm);

	const fs::path target = base / "target";
	const fs::path sym_base = base / "symlinked";
	const fs::path good_base = base / "good";
	fs::create_directories(target, rm);
	fs::create_directories(sym_base, rm);
	fs::create_directories(good_base, rm);

	std::error_code link_ec;
	fs::create_directory_symlink(target, sym_base / "ssl", link_ec);
	BOOST_REQUIRE_MESSAGE(!link_ec, "could not create test symlink: " << link_ec.message());

	const auto resolved = Certificates::Detail::GenerateOrReuseInSecureDirectories({ sym_base, good_base });
	BOOST_REQUIRE(resolved.has_value());
	BOOST_CHECK(resolved->private_key == good_base / "ssl" / "key.pem");
	BOOST_CHECK(fs::is_empty(target));

	fs::remove_all(base, rm);
}

BOOST_AUTO_TEST_SUITE_END()
