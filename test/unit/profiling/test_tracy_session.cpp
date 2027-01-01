#include <atomic>
#include <chrono>
#include <source_location>
#include <string>
#include <thread>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/test/unit_test.hpp>

#include "platform/environment.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "profiling/profiling_units/tracy_zone.h"
#include "profiling/tracy_profiler.h"
#include "profiling/tracy_session.h"

using namespace AqualinkAutomate;
using Profiling::TracySession;

namespace
{
	constexpr unsigned short TEST_PORT{ 18186 };

	bool IsPortOpen()
	{
		boost::asio::io_context io_context;
		boost::asio::ip::tcp::socket socket(io_context);
		boost::system::error_code error;
		socket.connect({ boost::asio::ip::address_v4::loopback(), TEST_PORT }, error);
		return !error;
	}

	// A thread of Tracy opens the port a short time after the start.
	bool PortOpensSoon()
	{
		for (int i = 0; i < 500; ++i)
		{
			if (IsPortOpen())
			{
				return true;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		return false;
	}

	struct TracySessionFixture
	{
		TracySessionFixture()
		{
			Platform::SetEnvVariableIfAbsent("TRACY_PORT", std::to_string(TEST_PORT).c_str());
			Platform::SetEnvVariableIfAbsent("TRACY_ONLY_LOCALHOST", "1");
			Platform::SetEnvVariableIfAbsent("TRACY_ONLY_IPV4", "1");
		}

		~TracySessionFixture()
		{
			TracySession::Stop();
			TracySession::FinishStop();
		}
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TracySession_TestSuite, TracySessionFixture)

BOOST_AUTO_TEST_CASE(TracySession_ThePortIsOpenOnlyWhileTracyIsOn)
{
	Profiling::Tracy_Profiler profiler;

	BOOST_CHECK(!TracySession::IsOn());
	BOOST_CHECK(!IsPortOpen());

	// More than one time, because the user can turn it on and off at will.
	for (int i = 0; i < 3; ++i)
	{
		profiler.Resume();
		BOOST_CHECK(TracySession::IsOn());
		BOOST_CHECK(PortOpensSoon());

		{
			const Profiling::TracyZone zone("TracySession_TestSuite::Zone", std::source_location::current());
			zone.Text("text");
			profiler.PlotValue("TracySession_TestSuite::Plot", static_cast<int64_t>(i));
			profiler.EmitFrameMark("TracySession_TestSuite::Frame");
		}

		profiler.Pause();
		BOOST_CHECK(TracySession::FinishStop());
		BOOST_CHECK(!IsPortOpen());
	}
}

BOOST_AUTO_TEST_CASE(TracySession_EventsWhileTracyIsOffAreSafe)
{
	Profiling::Tracy_Profiler profiler;

	const Profiling::TracyZone zone("TracySession_TestSuite::Off", std::source_location::current());
	BOOST_CHECK_NO_THROW(zone.Value(1));
	BOOST_CHECK_NO_THROW(profiler.Message("message"));
	BOOST_CHECK_NO_THROW(profiler.AppInfo("info"));
	BOOST_CHECK_NO_THROW(profiler.EmitFrameMark("frame"));
	BOOST_CHECK_NO_THROW(profiler.PlotValue("plot", 1.0));
}

BOOST_AUTO_TEST_CASE(TracySession_TheStopWaitsForAnOpenZone)
{
	TracySession::Start();

	{
		const Profiling::TracyZone zone("TracySession_TestSuite::Open", std::source_location::current());
		TracySession::Stop();
		BOOST_CHECK(!TracySession::FinishStop());
	}

	BOOST_CHECK(TracySession::FinishStop());
}

BOOST_AUTO_TEST_CASE(TracySession_AThreadOfAnEarlierSessionStaysOutOfALaterOne)
{
	bool is_first_allowed{ false };
	bool is_second_allowed{ true };

	TracySession::Start();

	std::atomic<int> step{ 0 };
	std::thread thread([&]()
	{
		is_first_allowed = static_cast<bool>(TracySession::Use{});
		step = 1;
		step.notify_all();
		step.wait(1);
		is_second_allowed = static_cast<bool>(TracySession::Use{});
	});

	step.wait(0);
	TracySession::Stop();
	BOOST_CHECK(TracySession::FinishStop());
	TracySession::Start();
	step = 2;
	step.notify_all();
	thread.join();

	BOOST_CHECK(is_first_allowed);
	BOOST_CHECK(!is_second_allowed);

	// A new thread is not affected.
	bool is_new_allowed{ false };
	std::thread([&]() { is_new_allowed = static_cast<bool>(TracySession::Use{}); }).join();
	BOOST_CHECK(is_new_allowed);
}

BOOST_AUTO_TEST_SUITE_END()
