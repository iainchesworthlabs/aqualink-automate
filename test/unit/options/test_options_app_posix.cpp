#include <vector>

#include <boost/test/unit_test.hpp>

#include <boost/program_options.hpp>

#include "exceptions/exception_optionshelporversion.h"
#include "options/options.h"
#include "options/options_app_options.h"

//
// The Windows service actions on platforms without a Service Control Manager.
// CMake adds this file for Linux and macOS only: on Windows the same path calls the
// SCM, so it is a manual, elevated check there. See test_options_app.cpp for the rest.
//

using namespace AqualinkAutomate;

namespace
{
	/// Minimal pipeline through CheckHelpAndVersion (the stage that runs
	/// HandleServiceInstallation). Mirrors main's ordering; only the App area is needed.
	auto RunHelpCheck(const std::vector<const char*>& args)
	{
		return Options::Initialise()
			| Options::Add(Options::App::OptionsProcessor{})
			| Options::Parse(static_cast<int>(args.size()), const_cast<char**>(args.data()))
			| Options::CheckHelpAndVersion()
			| Options::Finalise();
	}
}

BOOST_AUTO_TEST_SUITE(TestSuite_OptionsApp_Posix)

BOOST_AUTO_TEST_CASE(AppOptions_ServiceActionsAreRefused, *boost::unit_test::label("unit"))
{
	// The action prints "only supported on Windows" and exits via the same one-shot
	// mechanism as --help/--version.
	BOOST_CHECK_THROW(
		(void)RunHelpCheck({ "program", "--install-service" }),
		Exceptions::OptionsHelpOrVersion);
	BOOST_CHECK_THROW(
		(void)RunHelpCheck({ "program", "--uninstall-service" }),
		Exceptions::OptionsHelpOrVersion);
}

BOOST_AUTO_TEST_SUITE_END()
