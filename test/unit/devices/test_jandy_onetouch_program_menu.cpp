#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "jandy/devices/onetouch_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/capabilities/actuation_types.h"

#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"

#include "scheduling/controller_schedule.h"

#include "support/onetouch_panel_simulator.h"
#include "support/onetouch_test_device.h"
#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;

//=============================================================================
// The OneTouch Program menu, frame by frame: an emulated OneTouch against a simulated panel that
// answers each key with the frames of a real one (see onetouch_panel_simulator.h).
//=============================================================================

namespace
{
	using Capabilities::ActuationResult;
	using Panel = Test::OneTouchPanelSimulator;

	Scheduling::ControllerSchedule Spec(const std::string& target, int on_hour, int on_minute, int off_hour, int off_minute, uint8_t days = 0x7f)
	{
		Scheduling::ControllerSchedule program;
		program.target = target;
		program.days_of_week = days;
		program.on_hour = on_hour;
		program.on_minute = on_minute;
		program.off_hour = off_hour;
		program.off_minute = off_minute;
		return program;
	}

	struct ProgramMenuFixture : public Test::HubLocatorInjector
	{
		ProgramMenuFixture() :
			device(std::make_shared<Test::SeamedOneTouchDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(0x00)), *this, /*is_emulated*/ true)),
			store(this->Find<Scheduling::ControllerScheduleStore>())
		{
		}

		// Show the panel's home page and bring the device to NormalOperation on it.
		void Start(Panel& panel)
		{
			device->ForceScrapingFaultedForTest();
			panel.ShowSystemPage();
			panel.Poll(3);
			BOOST_REQUIRE(device->IsInNormalOperationForTest());
			panel.keys.clear();
		}

		// Poll until the keypad is free again.
		void Finish(Panel& panel, std::size_t limit = 1500)
		{
			for (std::size_t i = 0; i < limit; ++i)
			{
				panel.Poll();
				if (!device->KeypadBusyForTest()) { return; }
			}
			BOOST_FAIL("the keypad was still busy");
		}

		std::shared_ptr<Test::SeamedOneTouchDevice> device;
		std::shared_ptr<Scheduling::ControllerScheduleStore> store;
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_OneTouch_ProgramMenu, ProgramMenuFixture)

BOOST_AUTO_TEST_CASE(Create_WritesTheRequestedProgram)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);

	BOOST_REQUIRE(device->CreateControllerProgram(Spec("Pool Light", 18, 30, 22, 45, 0x1f)) == ActuationResult::Accepted);
	Finish(panel);

	const auto& programs = panel.equipment[9].programs;
	BOOST_REQUIRE_EQUAL(programs.size(), 1u);
	BOOST_CHECK((programs.front() == Panel::Program{ .on = (18 * 60) + 30, .off = (22 * 60) + 45, .days = "Weekdays" }));
}

BOOST_AUTO_TEST_CASE(Edit_ChangesOnlyTheRequestedProgram)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);

	BOOST_REQUIRE(device->EditControllerProgram(Spec("Spillway", 11, 0, 15, 0), Spec("Spillway", 11, 0, 16, 30)) == ActuationResult::Accepted);
	Finish(panel);

	auto expected = Panel::RecordedPanel();
	expected[11].programs.front().off = (16 * 60) + 30;
	for (std::size_t i = 0; i < expected.size(); ++i)
	{
		BOOST_TEST_CONTEXT(expected[i].name) { BOOST_CHECK(panel.equipment[i].programs == expected[i].programs); }
	}
}

BOOST_AUTO_TEST_CASE(Delete_RemovesOnlyTheRequestedProgram)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);

	BOOST_REQUIRE(device->DeleteControllerProgram(Spec("Spillway", 11, 0, 15, 0)) == ActuationResult::Accepted);
	Finish(panel);

	BOOST_CHECK(panel.equipment[11].programs.empty());
	BOOST_CHECK_EQUAL(panel.equipment[0].programs.size(), 1u);
}

// The last entry needs the longest scroll.
BOOST_AUTO_TEST_CASE(Create_ReachesTheLastEntryOfTheList)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);

	BOOST_REQUIRE(device->CreateControllerProgram(Spec("OneTouch 4", 9, 0, 10, 0)) == ActuationResult::Accepted);
	Finish(panel);

	BOOST_REQUIRE_EQUAL(panel.equipment[14].programs.size(), 1u);
	BOOST_CHECK((panel.equipment[14].programs.front() == Panel::Program{ .on = 9 * 60, .off = 10 * 60, .days = "All Days" }));
}

// "Spa" is also how "Spa Heat" and "Spa Jets" start.
BOOST_AUTO_TEST_CASE(Create_MatchesTheWholeName)
{
	auto equipment = Panel::RecordedPanel();
	std::swap(equipment[1], equipment[3]);   // Spa Heat before Spa
	Panel panel(std::move(equipment));
	Start(panel);

	BOOST_REQUIRE(device->CreateControllerProgram(Spec("Spa", 9, 0, 10, 0)) == ActuationResult::Accepted);
	Finish(panel);

	BOOST_CHECK_EQUAL(panel.equipment[3].programs.size(), 1u);
	BOOST_CHECK(panel.equipment[1].programs.empty());
}

// The recorded panel lists three "Swim Jet" entries: the name does not say which one is meant.
BOOST_AUTO_TEST_CASE(Create_DuplicateName_ChangesNothing)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);

	BOOST_REQUIRE(device->CreateControllerProgram(Spec("Swim Jet", 9, 0, 10, 0)) == ActuationResult::Accepted);
	Finish(panel);
	for (const auto& entry : panel.equipment)
	{
		if (entry.name == "Swim Jet") { BOOST_CHECK(entry.programs.empty()); }
	}

	// Once the list has been read, the request is refused at once.
	BOOST_REQUIRE(device->ReadControllerPrograms() == ActuationResult::Accepted);
	Finish(panel);
	BOOST_CHECK(device->CreateControllerProgram(Spec("swim jet", 9, 0, 10, 0)) == ActuationResult::NotSupported);
	BOOST_CHECK(device->DeleteControllerProgram(Spec("Swim Jet", 9, 0, 10, 0)) == ActuationResult::NotSupported);
	BOOST_CHECK(device->CreateControllerProgram(Spec("Pool Light", 9, 0, 10, 0)) == ActuationResult::Accepted);
}

//--- reading every program --------------------------------------------------

BOOST_AUTO_TEST_CASE(Read_FindsEveryProgram_AndChangesNothing)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);
	const auto revision = store->Revision();

	BOOST_CHECK(!device->IsReadingControllerPrograms());
	BOOST_REQUIRE(device->ReadControllerPrograms() == ActuationResult::Accepted);
	BOOST_CHECK(device->IsReadingControllerPrograms());
	BOOST_CHECK(device->ReadControllerPrograms() == ActuationResult::Busy);
	Finish(panel);
	BOOST_CHECK(!device->IsReadingControllerPrograms());

	// One reading, not one for each page.
	BOOST_CHECK_EQUAL(store->Revision(), revision + 1);
	BOOST_CHECK(store->Status() == Scheduling::ControllerScheduleStatus::Available);
	BOOST_CHECK_EQUAL(store->ActiveGroup(), "A");
	BOOST_CHECK_EQUAL(store->Unread(), 0);
	BOOST_REQUIRE_EQUAL(store->List().size(), 2u);
	BOOST_CHECK(Scheduling::IsSameProgram(store->List()[0], Spec("Filter Pump", 11, 0, 15, 0)));
	BOOST_CHECK(Scheduling::IsSameProgram(store->List()[1], Spec("Spillway", 11, 0, 15, 0)));
	BOOST_CHECK_EQUAL(store->List()[1].group, "A");

	const auto expected = Panel::RecordedPanel();
	for (std::size_t i = 0; i < expected.size(); ++i)
	{
		BOOST_CHECK(panel.equipment[i].programs == expected[i].programs);
	}
	BOOST_CHECK(panel.page == Panel::Page::ProgramList);
}

BOOST_AUTO_TEST_CASE(Read_SurvivesLostKeys)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);
	BOOST_REQUIRE(device->ReadControllerPrograms() == ActuationResult::Accepted);

	// Get to the list first: the navigator has its own recovery.
	for (int i = 0; (i < 100) && (panel.page != Panel::Page::ProgramList); ++i) { panel.Poll(); }
	panel.drop_every = 7;
	Finish(panel);

	BOOST_CHECK_EQUAL(store->List().size(), 2u);
	BOOST_CHECK_EQUAL(store->ActiveGroup(), "A");
}

BOOST_AUTO_TEST_CASE(Read_ShortList_EndsEitherWay)
{
	const Panel::Program morning{ .on = 6 * 60, .off = 7 * 60, .days = "Mon" };
	for (const auto ends : { Panel::ShortListEnds::Stops, Panel::ShortListEnds::StartsAgain })
	{
		Panel panel({ { "Filter Pump", { morning } }, { "Aux1", {} }, { "Aux2", { morning } } }, ends);
		Start(panel);

		BOOST_REQUIRE(device->ReadControllerPrograms() == ActuationResult::Accepted);
		Finish(panel);

		BOOST_REQUIRE_EQUAL(store->List().size(), 2u);
		BOOST_CHECK_EQUAL(store->List()[1].target, "Aux2");
		BOOST_CHECK_EQUAL(store->List()[1].days_of_week, 0x01);
	}
}

BOOST_AUTO_TEST_CASE(Read_EmptyGroup_CompletesWithNoPrograms)
{
	auto equipment = Panel::RecordedPanel();
	for (auto& item : equipment) { item.programs.clear(); }
	Panel panel(std::move(equipment));
	Start(panel);

	BOOST_REQUIRE(device->ReadControllerPrograms() == ActuationResult::Accepted);
	Finish(panel);

	BOOST_CHECK(store->Status() == Scheduling::ControllerScheduleStatus::Available);
	BOOST_CHECK(store->List().empty());
	BOOST_CHECK_EQUAL(store->Unread(), 0);
}

// Equipment that shares a name keeps its own entries, and a second reading replaces the first.
BOOST_AUTO_TEST_CASE(Read_DuplicateNames_AreAllListed)
{
	auto equipment = Panel::RecordedPanel();
	equipment[6].programs = { { .on = 8 * 60, .off = 9 * 60, .days = "All Days" } };
	equipment[8].programs = { { .on = 20 * 60, .off = 21 * 60, .days = "Weekends" } };
	Panel panel(std::move(equipment));
	Start(panel);

	for (int reading = 0; reading < 2; ++reading)
	{
		BOOST_REQUIRE(device->ReadControllerPrograms() == ActuationResult::Accepted);
		Finish(panel);

		BOOST_REQUIRE_EQUAL(store->List().size(), 4u);
		BOOST_CHECK_EQUAL(store->List()[1].id, "onetouch-Swim Jet-1");
		BOOST_CHECK_EQUAL(store->List()[1].on_hour, 8);
		BOOST_CHECK_EQUAL(store->List()[2].id, "onetouch-Swim Jet-2");
		BOOST_CHECK_EQUAL(store->List()[2].on_hour, 20);
	}
}

BOOST_AUTO_TEST_CASE(Read_SeveralProgramsOnOneDevice_CountsTheOnesNotShown)
{
	auto equipment = Panel::RecordedPanel();
	equipment[0].programs.push_back({ .on = 20 * 60, .off = 21 * 60, .days = "All Days" });
	equipment[0].programs.push_back({ .on = 22 * 60, .off = 23 * 60, .days = "All Days" });
	Panel panel(std::move(equipment));
	Start(panel);

	BOOST_REQUIRE(device->ReadControllerPrograms() == ActuationResult::Accepted);
	Finish(panel);

	BOOST_CHECK_EQUAL(store->List().size(), 2u);
	BOOST_CHECK_EQUAL(store->Unread(), 2);
}

BOOST_AUTO_TEST_CASE(Read_NotEmulated_IsNotSupported)
{
	Test::SeamedOneTouchDevice passive(std::make_shared<JandyDeviceType>(JandyDeviceId(0x40)), *this, /*is_emulated*/ false);
	BOOST_CHECK(passive.ReadControllerPrograms() == ActuationResult::NotSupported);
}

//=============================================================================
// The periodic visit to Set AquaPure, against the same panel
//=============================================================================

BOOST_AUTO_TEST_CASE(SetpointRefresh_ChlorinatorOn_ReadsThePageAndLeavesIt)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);

	device->EnableChlorinatorSetpointRefresh(std::chrono::seconds(300));
	panel.Poll();
	Finish(panel);
	panel.Poll(3);

	const auto chlorinators = this->Find<Kernel::DataHub>()->Chlorinators();
	BOOST_REQUIRE_EQUAL(chlorinators.size(), 1u);
	BOOST_CHECK_EQUAL(chlorinators.front()->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::ChlorinatorPoolSetpointTrait{}).value_or(0), 45);
	BOOST_CHECK(Panel::Page::Menu == panel.page);   // not left open on a page with values
	BOOST_CHECK_EQUAL(panel.set_time_opened, 0u);
}

// The command is done at once, and the app then reads the page that it had to leave.
BOOST_AUTO_TEST_CASE(SetpointRefresh_InterruptedByACommand_RunsAgainAfterIt)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);

	device->EnableChlorinatorSetpointRefresh(std::chrono::seconds(300));
	panel.Poll(4);
	BOOST_REQUIRE(device->KeypadBusyForTest());

	BOOST_REQUIRE(device->DeleteControllerProgram(Spec("Spillway", 11, 0, 15, 0)) == ActuationResult::Accepted);
	Finish(panel);
	BOOST_CHECK(panel.equipment[11].programs.empty());
	BOOST_CHECK(this->Find<Kernel::DataHub>()->Chlorinators().empty());

	// The program page is not one that the refresh can start from, so the refresh waits.
	panel.Poll(5);
	BOOST_CHECK(!device->KeypadBusyForTest());

	panel.ShowSystemPage();
	panel.Poll();
	BOOST_CHECK(device->KeypadBusyForTest());
	Finish(panel);
	BOOST_CHECK_EQUAL(this->Find<Kernel::DataHub>()->Chlorinators().size(), 1u);
}

BOOST_AUTO_TEST_CASE(SetpointRefresh_ChlorinatorOff_NeverOpensSetTime)
{
	Panel panel(Panel::RecordedPanel());
	panel.chlorinator_on = false;
	Start(panel);

	device->EnableChlorinatorSetpointRefresh(std::chrono::seconds(300));
	panel.Poll();
	Finish(panel);
	panel.Poll(50);

	BOOST_CHECK_EQUAL(panel.set_time_opened, 0u);
	BOOST_CHECK(Panel::Page::System == panel.page);
	BOOST_CHECK_EQUAL(std::ranges::count(panel.keys, Panel::Keys::Select), 1);   // Menu / Help only
}

//=============================================================================
// The clock of the panel, on the Set Time page of the same panel
//=============================================================================

namespace
{
	using LocalMinute = OneTouch::SetClockGoal::LocalMinute;

	LocalMinute At(int year, unsigned month, unsigned day, int hour, int minute)
	{
		return std::chrono::local_days{ std::chrono::year{ year } / std::chrono::month{ month } / std::chrono::day{ day } } + std::chrono::hours{ hour } + std::chrono::minutes{ minute };
	}

	auto Always(LocalMinute time)
	{
		return [time]() { return std::optional{ time }; };
	}
}

BOOST_AUTO_TEST_CASE(SetClock_SetsEachField)
{
	struct Case { std::array<int, 5> panel; LocalMinute time; std::array<int, 5> expected; };
	const std::vector<Case> cases
	{
		{ { 12, 25, 26, 15, 19 }, At(2026, 12, 25, 15, 24), { 12, 25, 26, 15, 24 } },   // five minutes slow
		{ { 10, 4, 26, 2, 30 }, At(2026, 10, 4, 3, 30), { 10, 4, 26, 3, 30 } },         // daylight saving
		{ { 4, 5, 26, 12, 58 }, At(2026, 4, 5, 11, 2), { 4, 5, 26, 11, 2 } },           // PM to AM, and past zero
		{ { 1, 1, 11, 0, 0 }, At(2026, 12, 31, 23, 45), { 12, 31, 26, 23, 45 } },       // all fields
	};

	for (const auto& test : cases)
	{
		Panel panel(Panel::RecordedPanel());
		panel.clock = test.panel;
		Start(panel);

		device->StartClockGoal(Always(test.time));
		Finish(panel);
		panel.Poll(2);

		BOOST_CHECK_EQUAL_COLLECTIONS(panel.clock.begin(), panel.clock.end(), test.expected.begin(), test.expected.end());
		BOOST_CHECK(Panel::Page::System == panel.page);
	}
}

BOOST_AUTO_TEST_CASE(SetClock_LostKeys_StillSetsTheTime)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);
	device->StartClockGoal(Always(At(2026, 12, 25, 15, 40)));
	for (int i = 0; (i < 50) && (Panel::Page::SetTime != panel.page); ++i) { panel.Poll(); }
	panel.drop_every = 5;
	for (int i = 0; (i < 300) && (40 != panel.clock[4]) && device->KeypadBusyForTest(); ++i) { panel.Poll(); }

	// A lost arrow key is pressed again. A lost Select is not, because a second one could act on the
	// next field, so then the clock keeps its time.
	BOOST_CHECK((40 == panel.clock[4]) || (19 == panel.clock[4]));
	BOOST_CHECK_EQUAL(panel.clock[3], 15);
	BOOST_CHECK_EQUAL(panel.clock[1], 25);
}

BOOST_AUTO_TEST_CASE(SetClock_AFieldThatDoesNotContinue_LeavesTheClockAlone)
{
	Panel panel(Panel::RecordedPanel());
	panel.clock_field_stuck = 2;
	Start(panel);

	device->StartClockGoal(Always(At(2026, 12, 25, 15, 24)));
	Finish(panel);
	panel.Poll(3);

	BOOST_CHECK_EQUAL(panel.clock[4], 19);
	BOOST_CHECK(Panel::Page::SetTime != panel.page);
	BOOST_CHECK_EQUAL(std::ranges::count(panel.keys, Panel::Keys::Select), 5);   // two to open the page, three fields
}

// The hour changes after the app has set it.
BOOST_AUTO_TEST_CASE(SetClock_TheHourChangesOnTheWay_LeavesTheClockAlone)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);

	device->StartClockGoal([&panel]() -> std::optional<LocalMinute>
		{
			return (std::ranges::count(panel.keys, Panel::Keys::Select) < 6) ? At(2026, 12, 25, 15, 59) : At(2026, 12, 25, 16, 0);
		});
	Finish(panel);
	panel.Poll(3);

	BOOST_CHECK_EQUAL(panel.clock[3], 15);
	BOOST_CHECK_EQUAL(panel.clock[4], 19);
	BOOST_CHECK(Panel::Page::SetTime != panel.page);
}

// Off by default: a wrong clock alone does not open the page.
BOOST_AUTO_TEST_CASE(SetClock_NotEnabled_NeverOpensSetTime)
{
	Panel panel(Panel::RecordedPanel());
	Start(panel);
	const auto now = std::chrono::system_clock::now();
	this->Find<Kernel::DataHub>()->NotePanelClock(Kernel::ToLocalMinute(now).value() - std::chrono::hours{ 1 }, now);

	panel.Poll(50);
	BOOST_CHECK_EQUAL(panel.set_time_opened, 0u);
	BOOST_CHECK(panel.keys.empty());
}

BOOST_AUTO_TEST_SUITE_END()
