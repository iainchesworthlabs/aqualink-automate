#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <boost/test/unit_test.hpp>

#include "utility/atomic_file.h"

namespace fs = std::filesystem;
using AqualinkAutomate::Utility::FileAccess;
using AqualinkAutomate::Utility::PreserveDamagedFile;
using AqualinkAutomate::Utility::WriteFileAtomically;

namespace
{
	struct AtomicFileFixture
	{
		fs::path Dir{ fs::temp_directory_path() / "aqualink_atomic_file_tests" };

		AtomicFileFixture()
		{
			fs::remove_all(Dir);
			fs::create_directories(Dir);
		}

		~AtomicFileFixture()
		{
			std::error_code ignored;
			fs::remove_all(Dir, ignored);
		}

		static std::string ReadAll(const fs::path& file)
		{
			std::ifstream in(file, std::ios::binary);
			return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
		}

		static void WriteRaw(const fs::path& file, const std::string& contents)
		{
			std::ofstream(file, std::ios::binary) << contents;
		}
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_AtomicFile, AtomicFileFixture)

BOOST_AUTO_TEST_CASE(Write_ReplacesTheTargetAndLeavesNoTemporaryFile)
{
	const auto target = Dir / "state.json";
	WriteRaw(target, "old");

	BOOST_REQUIRE(WriteFileAtomically(target, "new\ncontents").has_value());

	BOOST_CHECK_EQUAL(ReadAll(target), "new\ncontents");
	BOOST_CHECK(!fs::exists(Dir / "state.json.tmp"));
}

BOOST_AUTO_TEST_CASE(Write_MissingDirectoryIsReported)
{
	const auto written = WriteFileAtomically(Dir / "missing" / "state.json", "x");

	BOOST_REQUIRE(!written.has_value());
	BOOST_CHECK(!written.error().empty());
}

BOOST_AUTO_TEST_CASE(Write_FailedReplaceRemovesTheTemporaryFile)
{
	// A non-empty directory cannot be replaced by a file on any platform.
	const auto target = Dir / "occupied";
	fs::create_directories(target / "child");

	BOOST_CHECK(!WriteFileAtomically(target, "x").has_value());
	BOOST_CHECK(fs::exists(target / "child"));
	BOOST_CHECK(!fs::exists(Dir / "occupied.tmp"));
}

BOOST_AUTO_TEST_CASE(Write_ShortWriteKeepsThePreviousFile)
{
	// /dev/full accepts the open and fails every write with ENOSPC, which is what a
	// full disk looks like. Only Linux has it; elsewhere there is nothing to run.
	if (!fs::exists("/dev/full"))
	{
		BOOST_TEST_MESSAGE("no /dev/full on this platform; full-disk case not exercised");
		return;
	}

	const auto target = Dir / "state.json";
	WriteRaw(target, "previous contents");
	fs::create_symlink("/dev/full", Dir / "state.json.tmp");

	BOOST_CHECK(!WriteFileAtomically(target, "replacement").has_value());
	BOOST_CHECK_EQUAL(ReadAll(target), "previous contents");
}

BOOST_AUTO_TEST_CASE(Write_OwnerOnlyRemovesGroupAndOtherAccess)
{
	const auto target = Dir / "secret.json";

	BOOST_REQUIRE(WriteFileAtomically(target, "secret", FileAccess::OwnerOnly).has_value());
	BOOST_CHECK_EQUAL(ReadAll(target), "secret");

	// Skip the mode check where the file system does not keep POSIX modes.
	const auto probe = Dir / "probe";
	WriteRaw(probe, "x");
	fs::permissions(probe, fs::perms::owner_read | fs::perms::owner_write);
	const auto unwanted = fs::perms::group_all | fs::perms::others_all;

	if ((fs::status(probe).permissions() & unwanted) == fs::perms::none)
	{
		BOOST_CHECK((fs::status(target).permissions() & unwanted) == fs::perms::none);
	}
}

BOOST_AUTO_TEST_CASE(PreserveDamaged_CopiesAndReplacesAnEarlierCopy)
{
	const auto file = Dir / "schedules.json";
	WriteRaw(file, "second");
	WriteRaw(Dir / "schedules.json.damaged", "first, and longer");

	const auto copy = PreserveDamagedFile(file);

	BOOST_REQUIRE(copy.has_value());
	BOOST_CHECK_EQUAL(ReadAll(*copy), "second");
	BOOST_CHECK_EQUAL(ReadAll(file), "second");
}

BOOST_AUTO_TEST_CASE(PreserveDamaged_MissingFileReturnsNothing)
{
	BOOST_CHECK(!PreserveDamagedFile(Dir / "absent.json").has_value());
}

BOOST_AUTO_TEST_SUITE_END()
