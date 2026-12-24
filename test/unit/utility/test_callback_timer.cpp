#include <chrono>
#include <memory>

#include <boost/asio/io_context.hpp>
#include <boost/test/unit_test.hpp>

#include "utility/callback_timer.h"

using namespace AqualinkAutomate;
using namespace std::chrono_literals;

namespace
{
	struct TimerFixture
	{
		boost::asio::io_context ioc;
		int calls{ 0 };
	};
}
// anonymous namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_CallbackTimer, TimerFixture)

BOOST_AUTO_TEST_CASE(StartOnce_CallsOnce)
{
	Utility::CallbackTimer timer(ioc.get_executor(), [this] { ++calls; });
	timer.StartOnce(1ms);

	ioc.run_for(5s);   // Returns as soon as nothing is waiting.
	BOOST_CHECK_EQUAL(calls, 1);
	BOOST_CHECK(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(StartRepeating_CallsUntilStoppedByTheCallback)
{
	std::unique_ptr<Utility::CallbackTimer> timer;
	timer = std::make_unique<Utility::CallbackTimer>(ioc.get_executor(), [&]
		{
			if (3 == ++calls)
			{
				timer->Stop();
			}
		});
	timer->StartRepeating(1ms);

	ioc.run_for(5s);
	BOOST_CHECK_EQUAL(calls, 3);
	BOOST_CHECK(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(StartOnce_ReplacesTheEarlierSchedule)
{
	Utility::CallbackTimer timer(ioc.get_executor(), [this] { ++calls; });
	timer.StartRepeating(1ms);
	timer.StartOnce(2ms);

	ioc.run_for(5s);
	BOOST_CHECK_EQUAL(calls, 1);
}

// Both timers have expired when the io_context runs, so the second wait can no longer be
// cancelled. Its callback must still not run.
BOOST_AUTO_TEST_CASE(DestroyedTimer_DoesNotCallAfterItsWaitExpired)
{
	auto second = std::make_unique<Utility::CallbackTimer>(ioc.get_executor(), [this] { ++calls; });
	Utility::CallbackTimer first(ioc.get_executor(), [&] { second.reset(); });
	first.StartOnce(-2ms);
	second->StartOnce(-1ms);

	ioc.run_for(5s);
	BOOST_CHECK_EQUAL(calls, 0);
}

BOOST_AUTO_TEST_CASE(CallbackMayDestroyTheTimer)
{
	std::unique_ptr<Utility::CallbackTimer> timer;
	timer = std::make_unique<Utility::CallbackTimer>(ioc.get_executor(), [&] { ++calls; timer.reset(); });
	timer->StartRepeating(1ms);

	ioc.run_for(5s);
	BOOST_CHECK_EQUAL(calls, 1);
}

BOOST_AUTO_TEST_SUITE_END()
