#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>

#include <boost/asio/io_context.hpp>
#include <boost/test/unit_test.hpp>

#include "options/options_scheduling_options.h"
#include "scheduling/controller_schedule.h"
#include "scheduling/promotion_constraints.h"
#include "scheduling/schedule_handover.h"
#include "scheduling/scheduler_service.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Scheduling;

namespace
{
	struct HandoverFixture : Test::HubLocatorInjector
	{
		Options::Scheduling::SchedulingSettings settings;
		boost::asio::io_context io;
		std::shared_ptr<SchedulerService> service;
		std::shared_ptr<ControllerScheduleStore> store{ std::make_shared<ControllerScheduleStore>() };
		std::shared_ptr<ScheduleHandover> handover;
		std::chrono::steady_clock::time_point now{ std::chrono::steady_clock::now() };
		ControllerSchedule program;
		SchedulePair pair;

		HandoverFixture()
		{
			settings.schedules_file = (std::filesystem::temp_directory_path() / "aqualink_handover_test.json").string();
			Clean();
			service = std::make_shared<SchedulerService>(io, *this, settings);
			handover = std::make_shared<ScheduleHandover>(store, service);
			handover->SetClock([this] { return now; });
			store->OnChanged([this] { handover->Settle(); });

			program.target = "Filter Pump"; program.days_of_week = 0x7f; program.on_hour = 9; program.off_hour = 17;
			std::string error;
			pair = *SplitProgram(program, error);
			BOOST_REQUIRE(service->CreatePair(pair.on, pair.off));
			handover->Await(pair.on.uuid, pair.off.uuid, program);
		}
		~HandoverFixture() { Clean(); }

		void Clean() const
		{
			std::error_code ec;
			std::filesystem::remove(settings.schedules_file, ec);
			std::filesystem::remove(settings.schedules_file + ".tmp", ec);
		}

		void ControllerLists(std::vector<ControllerSchedule> programs) { store->Replace(ControllerScheduleStatus::Available, std::move(programs)); }
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_ScheduleHandover, HandoverFixture)

BOOST_AUTO_TEST_CASE(AppSchedulesStayUntilTheControllerListsTheProgram)
{
	auto half_written = program;
	half_written.off_hour = 13;
	ControllerLists({ half_written });
	BOOST_CHECK_EQUAL(service->List().size(), 2u);
	BOOST_CHECK(handover->IsAwaiting(pair.off.uuid));

	ControllerLists({ program });
	BOOST_CHECK(service->List().empty());
	BOOST_CHECK(!handover->IsAwaiting(pair.off.uuid));
}

BOOST_AUTO_TEST_CASE(AnUnconfirmedPromotionKeepsTheAppSchedules)
{
	now += ScheduleHandover::CONFIRM_TIMEOUT;
	ControllerLists({ program });
	BOOST_CHECK_EQUAL(service->List().size(), 2u);
	BOOST_CHECK(!handover->IsAwaiting(pair.on.uuid));
}

BOOST_AUTO_TEST_CASE(AppSchedulesEditedMeanwhileAreKept)
{
	auto edited = pair.off;
	edited.hour = 18;
	BOOST_REQUIRE(service->Replace(pair.off.uuid, edited));
	ControllerLists({ program });
	BOOST_CHECK_EQUAL(service->List().size(), 2u);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_CASE(CreatePair_WhenTheFileCannotBeWritten_AddsNeither, Test::HubLocatorInjector)
{
	Options::Scheduling::SchedulingSettings settings;
	settings.schedules_file = (std::filesystem::temp_directory_path() / "aqualink_no_such_dir" / "schedules.json").string();
	boost::asio::io_context io;
	SchedulerService service(io, *this, settings);

	Schedule on;
	Schedule off;
	BOOST_CHECK(!service.CreatePair(on, off));
	BOOST_CHECK(service.List().empty());
}
