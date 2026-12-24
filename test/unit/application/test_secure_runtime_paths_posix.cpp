#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <system_error>

#include "application/secure_runtime_paths.h"

namespace fs = std::filesystem;
using namespace AqualinkAutomate;

//=============================================================================
// PrepareSecureDirectory on POSIX: owner-only permission bits and symlinks.
// CMake adds this file for Linux and macOS only. The tests that apply to every
// platform are in test_secure_runtime_paths.cpp.
//=============================================================================

BOOST_AUTO_TEST_SUITE(TestSuite_SecureRuntimePaths_Posix)

BOOST_AUTO_TEST_CASE(PrepareSecureDirectory_CreatesOwnerOnlyDirectory)
{
	const fs::path dir = fs::temp_directory_path() / "aqualink_secure_perms_test" / "ssl";
	std::error_code rm;
	fs::remove_all(dir.parent_path(), rm);

	BOOST_REQUIRE(Application::PrepareSecureDirectory(dir));

	// The directory must be owner-only (0700): no group/other access.
	const auto perms = fs::status(dir).permissions();
	BOOST_CHECK((perms & fs::perms::group_all) == fs::perms::none);
	BOOST_CHECK((perms & fs::perms::others_all) == fs::perms::none);

	fs::remove_all(dir.parent_path(), rm);
}

BOOST_AUTO_TEST_CASE(PrepareSecureDirectory_RejectsSymlink)
{
	// A symlink planted where the secure dir is expected must be refused rather
	// than followed to its (attacker-chosen) target.
	const fs::path root = fs::temp_directory_path() / "aqualink_secure_symlink_test";
	std::error_code rm;
	fs::remove_all(root, rm);
	fs::create_directories(root, rm);

	const fs::path real_target = root / "real";
	const fs::path link = root / "link";
	fs::create_directories(real_target, rm);

	std::error_code ln_ec;
	fs::create_directory_symlink(real_target, link, ln_ec);
	BOOST_REQUIRE_MESSAGE(!ln_ec, "could not create test symlink: " << ln_ec.message());

	BOOST_CHECK(!Application::PrepareSecureDirectory(link));

	fs::remove_all(root, rm);
}

BOOST_AUTO_TEST_SUITE_END()
