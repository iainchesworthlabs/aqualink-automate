#include <thread>

#include <boost/test/unit_test.hpp>

#include "utility/thread_checker.h"

using namespace AqualinkAutomate;

BOOST_AUTO_TEST_SUITE(TestSuite_ThreadChecker)

BOOST_AUTO_TEST_CASE(CreatingThread_IsTheOwner)
{
	const Utility::ThreadChecker checker;

	BOOST_CHECK(checker.IsOwnerThread());
	checker.Check();
}

BOOST_AUTO_TEST_CASE(OtherThread_IsNotTheOwner)
{
	const Utility::ThreadChecker checker;
	bool is_owner = true;

	std::thread other([&checker, &is_owner] { is_owner = checker.IsOwnerThread(); });
	other.join();

	BOOST_CHECK(!is_owner);
}

BOOST_AUTO_TEST_SUITE_END()
