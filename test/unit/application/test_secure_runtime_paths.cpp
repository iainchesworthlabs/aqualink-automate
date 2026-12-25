#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <system_error>

#include "application/secure_runtime_paths.h"

namespace fs = std::filesystem;
using namespace AqualinkAutomate;

//=============================================================================
// Secure per-user runtime directories for generated TLS material.
//
// The security-critical property (SonarCloud S5443): the fallback location for
// an auto-generated private key must NEVER be a world-writable directory such
// as the system temp dir. PrepareSecureDirectory must additionally refuse a
// symlinked or foreign-owned path so it cannot be redirected/pre-seeded.
//=============================================================================

BOOST_AUTO_TEST_SUITE(TestSuite_SecureRuntimePaths)

BOOST_AUTO_TEST_CASE(RuntimeStateDirectories_NeverUnderTheWorldWritableTempDir)
{
	std::error_code ec;
	const fs::path tmp = fs::temp_directory_path(ec);

	for (const fs::path& dir : Application::SecureRuntimeStateDirectories())
	{
		// No candidate may be the temp dir itself or live beneath it.
		BOOST_CHECK(dir != tmp);
		const auto rel = fs::relative(dir, tmp, ec);
		const bool under_tmp = !ec && !rel.empty() && *rel.begin() != "..";
		BOOST_CHECK_MESSAGE(!under_tmp, "candidate must not be under the temp dir: " << dir.string());
	}
}

BOOST_AUTO_TEST_CASE(PrepareSecureDirectory_CreatesUsableSelfOwnedDirectory)
{
	const fs::path dir = fs::temp_directory_path() / "aqualink_secure_prep_test" / "ssl";
	std::error_code rm;
	fs::remove_all(dir.parent_path(), rm);

	BOOST_REQUIRE(Application::PrepareSecureDirectory(dir));
	BOOST_CHECK(fs::exists(dir));
	BOOST_CHECK(fs::is_directory(dir));

	// Idempotent: a second call on the now-existing, self-owned dir still succeeds.
	BOOST_CHECK(Application::PrepareSecureDirectory(dir));

	fs::remove_all(dir.parent_path(), rm);
}

BOOST_AUTO_TEST_CASE(PrepareSecureDirectory_RejectsEmptyPath)
{
	BOOST_CHECK(!Application::PrepareSecureDirectory(fs::path{}));
}

BOOST_AUTO_TEST_SUITE_END()
