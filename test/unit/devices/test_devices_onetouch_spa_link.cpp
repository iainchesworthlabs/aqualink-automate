#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "devices/onetouch/onetouch_goals.h"
#include "devices/onetouch/onetouch_keypad.h"
#include "devices/onetouch/onetouch_spa_link_goal.h"
#include "jandy/devices/capabilities/actuation_types.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/onetouch_device.h"
#include "jandy/messages/jandy_message_ids.h"
#include "jandy/messages/jandy_message_message_long.h"
#include "kernel/data_hub.h"
#include "navigation/navigator.h"
#include "navigation/onetouch_menu_model.h"
#include "simulator/simulated_onetouch.h"
#include "simulator/simulated_pool.h"
#include "utility/screen_data_page.h"
#include "utility/spa_switch_assignment.h"

#include "support/unit_test_hublocatorinjector.h"
#include "support/unit_test_onetouchdevice.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using namespace AqualinkAutomate::Devices::OneTouch;
using namespace std::chrono_literals;

using Activities = Kernel::SpaLink::Activities;
using Capabilities::ActuationResult;

//=============================================================================
// The Spa Link buttons in the System Setup menu. The goal runs against the menus of
// the simulated controller, which has three functions with the name "Swim Jet".
//=============================================================================

namespace
{
	// Positions in SimulatedPool::SpaLinkFunctions().
	constexpr std::size_t FILTER_PUMP{ 0 };
	constexpr std::size_t FIRST_SWIM_JET{ 7 };
	constexpr std::size_t SECOND_SWIM_JET{ 8 };
	constexpr std::size_t THIRD_SWIM_JET{ 9 };
	constexpr std::size_t ALL_OFF{ 14 };

	struct SpaLinkFixture : public Test::HubLocatorInjector
	{
		using KeyFilter = std::function<std::uint8_t(std::uint8_t)>;

		SpaLinkFixture() :
			hub(Find<Kernel::DataHub>()),
			model(Navigation::CreateOneTouchMenuModel()),
			navigator(model),
			page(Simulator::SimulatedOneTouch::SCREEN_ROWS),
			device_id(JandyDeviceId(0x40)),
			keypad(pool)
		{
			keypad.Restart(now);
			Receive();
			now += 1min;   // the end of the splash screen
		}

		// Apply what the controller sends until it has nothing more.
		void Receive()
		{
			while (const auto frame = keypad.NextFrame(now))
			{
				const auto command = static_cast<Messages::JandyMessageIds>(frame->Command);
				if (Messages::JandyMessageIds::PDA_Clear == command)
				{
					for (std::size_t line = 0; line < page.Size(); ++line) { page[line].Text.clear(); }
					cursor = Navigation::Navigator::CURSOR_LINE_NONE;
				}
				else if (Messages::JandyMessageIds::PDA_Highlight == command)
				{
					cursor = (frame->Data[0] < page.Size()) ? frame->Data[0] : Navigation::Navigator::CURSOR_LINE_NONE;
				}
				else if (Messages::JandyMessageIds::MessageLong == command)
				{
					page[frame->Data[0]].Text = has_old_bytes ? DecodeWithOldBytes(frame->Data) : std::string(frame->Data.begin() + 1, frame->Data.end());
				}
			}
		}

		// A real panel fills a short name with a NUL and the bytes of its memory, which are different each
		// time. Send the name through the decoder with the endings of a recording.
		std::string DecodeWithOldBytes(const std::vector<std::uint8_t>& data)
		{
			static const std::vector<std::vector<std::uint8_t>> OLD_BYTES{
				{ 0x00, 0x00, 0x28, 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x40, 0x80, 0x00, 0xa0 }, { 0x00, 0x00, 0x27, 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x26, 0x00, 0x00, 0x00 },
				{ 0x00, 'e', 'r', ' ', 'P', 'u', 'm', 'p', 0x00 }
			};

			auto end = data.end();
			while ((end != data.begin() + 1) && (' ' == *(end - 1))) { --end; }

			std::vector<std::uint8_t> bytes{ 0x10, 0x02, 0x41, 0x04 };
			bytes.insert(bytes.end(), data.begin(), end);
			const auto& old_bytes = OLD_BYTES[line_count++ % OLD_BYTES.size()];
			bytes.insert(bytes.end(), old_bytes.begin(), old_bytes.end());
			bytes.insert(bytes.end(), { 0x00, 0x10, 0x03 });

			Messages::JandyMessage_MessageLong message;
			BOOST_REQUIRE(message.DeserializeContents(std::span<const std::uint8_t>(bytes)));
			return message.Line();
		}

		// Run the goal to its end, one step for each status message of the controller.
		GoalStatus Run(IKeypadGoal& goal, const KeyFilter& filter = {})
		{
			for (int poll = 0; poll < 6000; ++poll)
			{
				now += 250ms;
				Receive();
				navigator.OnStatusMessageReceived();

				KeypadContext ctx{ device_id, page, cursor, navigator };
				if (const auto status = goal.Step(ctx); GoalStatus::Running != status)
				{
					navigator.Reset();
					return status;
				}
				if (!ctx.emitted_key.has_value())
				{
					continue;
				}

				auto key = KeyCode(ctx.emitted_key.value());
				if (filter) { key = filter(key); }
				if (0 != key)
				{
					keys.push_back(key);
					keypad.OnKey(key, now);
				}
			}
			BOOST_FAIL("The goal did not end");
			return GoalStatus::Failed;
		}

		static std::uint8_t KeyCode(Navigation::NavKeyCommand key)
		{
			using KeyCommands = OneTouchDevice::KeyCommands;
			switch (key)
			{
			case Navigation::NavKeyCommand::Select:   return static_cast<std::uint8_t>(KeyCommands::Select);
			case Navigation::NavKeyCommand::Back:     return static_cast<std::uint8_t>(KeyCommands::Back_Or_Select2);
			case Navigation::NavKeyCommand::LineUp:   return static_cast<std::uint8_t>(KeyCommands::LineUp);
			case Navigation::NavKeyCommand::LineDown: return static_cast<std::uint8_t>(KeyCommands::LineDown);
			default:                                  return static_cast<std::uint8_t>(KeyCommands::NoKeyCommand);
			}
		}

		GoalStatus Read()
		{
			SpaLinkGoal goal(hub);
			return Run(goal);
		}

		GoalStatus Change(const std::map<std::uint8_t, std::string>& changes, const KeyFilter& filter = {})
		{
			SpaLinkGoal goal(hub, changes);
			return Run(goal, filter);
		}

		std::shared_ptr<Kernel::DataHub> hub;
		Navigation::MenuModel model;
		Navigation::Navigator navigator;
		Utility::ScreenDataPage page;
		std::uint8_t cursor{ Navigation::Navigator::CURSOR_LINE_NONE };
		JandyDeviceType device_id;
		Simulator::SimulatedPool pool;
		Simulator::SimulatedOneTouch keypad;
		Simulator::SimulatedOneTouch::Clock::time_point now{ Simulator::SimulatedOneTouch::Clock::now() };
		std::vector<std::uint8_t> keys;
		bool has_old_bytes{ false };
		std::size_t line_count{ 0 };
	};

	const std::map<std::uint8_t, std::string> BUTTONS_AT_START{
		{ 1, "Spa" }, { 2, "Spa Heat" }, { 3, "Spa Jets" }, { 4, "Swim Jet" }, { 5, "Swim Jet" }, { 6, "Swim Jet" }, { 7, "Pool Light" }, { 8, "Air Blower" }
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(OneTouchSpaLinkGoal_TestSuite, SpaLinkFixture)

BOOST_AUTO_TEST_CASE(Read_FindsAllButtonsAndFunctions_AndChangesNothing)
{
	const auto before = pool.SpaLinkButtons();

	BOOST_REQUIRE(GoalStatus::Done == Read());

	const auto& state = hub->SpaLink;
	BOOST_CHECK(Activities::Done == state.Activity);
	BOOST_CHECK(state.Buttons == BUTTONS_AT_START);
	BOOST_REQUIRE_EQUAL(state.Functions.size(), Simulator::SimulatedPool::SpaLinkFunctions().size());
	BOOST_CHECK_EQUAL(state.Functions[FILTER_PUMP], "Filter Pump");
	BOOST_CHECK_EQUAL(state.Functions[ALL_OFF], "All OFF");
	BOOST_CHECK_EQUAL(state.Functions[FIRST_SWIM_JET], "Swim Jet (1)");
	BOOST_CHECK_EQUAL(state.Functions[THIRD_SWIM_JET], "Swim Jet (3)");
	BOOST_CHECK(pool.SpaLinkButtons() == before);
	BOOST_CHECK_EQUAL(page[0].Text, "  System Setup  ");
}

// The old bytes after a name change from one pass to the next. The names must not.
BOOST_AUTO_TEST_CASE(Read_WithOldBytesAfterTheNames_FindsTheEndOfTheList)
{
	has_old_bytes = true;
	BOOST_REQUIRE(GoalStatus::Done == Read());

	BOOST_CHECK(hub->SpaLink.Buttons == BUTTONS_AT_START);
	BOOST_REQUIRE_EQUAL(hub->SpaLink.Functions.size(), Simulator::SimulatedPool::SpaLinkFunctions().size());
	BOOST_CHECK_EQUAL(hub->SpaLink.Functions[FILTER_PUMP], "Filter Pump");
	BOOST_CHECK_EQUAL(hub->SpaLink.Functions[THIRD_SWIM_JET], "Swim Jet (3)");
	BOOST_CHECK_EQUAL(hub->SpaLink.Functions[ALL_OFF], "All OFF");
}

// The panel does not show which of the equal names a button has, and a person can have changed it.
BOOST_AUTO_TEST_CASE(Read_RemovesAnOldNumber)
{
	hub->SpaLink.Buttons[4] = "Swim Jet (3)";
	BOOST_REQUIRE(GoalStatus::Done == Read());
	BOOST_CHECK_EQUAL(hub->SpaLink.Buttons[4], "Swim Jet");
}

BOOST_AUTO_TEST_CASE(Change_SetsTheButtons_AndNoOthers)
{
	BOOST_REQUIRE(GoalStatus::Done == Read());
	auto expected = pool.SpaLinkButtons();
	expected[3] = THIRD_SWIM_JET;
	expected[4] = ALL_OFF;
	expected[7] = FIRST_SWIM_JET;

	BOOST_REQUIRE(GoalStatus::Done == Change({ { 4, "Swim Jet (3)" }, { 5, "All OFF" }, { 8, "Swim Jet (1)" } }));

	BOOST_CHECK(pool.SpaLinkButtons() == expected);
	const auto& state = hub->SpaLink;
	BOOST_CHECK(Activities::Done == state.Activity);
	BOOST_CHECK(state.Requested.empty());
	BOOST_CHECK_EQUAL(state.Buttons.at(4), "Swim Jet (3)");
	BOOST_CHECK_EQUAL(state.Buttons.at(5), "All OFF");
	BOOST_CHECK_EQUAL(state.Buttons.at(8), "Swim Jet (1)");
}

// The app does not count its keys, so a key that the panel did not get does no harm.
BOOST_AUTO_TEST_CASE(Change_WithALostKey_SavesTheRequestedFunctionOrReportsAFailure)
{
	BOOST_REQUIRE(GoalStatus::Done == Read());
	const auto at_start = pool.SpaLinkButtons();
	keys.clear();
	BOOST_REQUIRE(GoalStatus::Done == Change({ { 1, "Swim Jet (3)" } }));
	const auto key_count = keys.size();

	for (std::size_t lost = 0; lost < key_count; ++lost)
	{
		pool.SpaLinkButtons() = at_start;
		std::size_t sent{ 0 };
		const auto status = Change({ { 1, "Swim Jet (3)" } }, [&sent, lost](std::uint8_t key) { return (sent++ == lost) ? std::uint8_t{ 0 } : key; });

		const bool is_correct = (THIRD_SWIM_JET == pool.SpaLinkButtons()[0]);
		BOOST_CHECK_MESSAGE(is_correct || (GoalStatus::Failed == status), "key " << lost);
		BOOST_CHECK((GoalStatus::Failed == status) == (Activities::Failed == hub->SpaLink.Activity));
		for (std::size_t button = 1; button < at_start.size(); ++button)
		{
			BOOST_CHECK_EQUAL(pool.SpaLinkButtons()[button], at_start[button]);
		}
	}
}

// Somebody can change a label after the read.
BOOST_AUTO_TEST_CASE(Change_StopsIfTheListOfFunctionsIsDifferent)
{
	BOOST_REQUIRE(GoalStatus::Done == Read());
	std::ranges::replace(hub->SpaLink.Functions, std::string{ "Spa Jets" }, std::string{ "Waterfall" });
	const auto before = pool.SpaLinkButtons();

	BOOST_CHECK(GoalStatus::Failed == Change({ { 3, "All OFF" } }));
	BOOST_CHECK(Activities::Failed == hub->SpaLink.Activity);
	BOOST_CHECK_EQUAL(hub->SpaLink.Requested.at(3), "All OFF");
	BOOST_CHECK(pool.SpaLinkButtons() == before);
}

BOOST_AUTO_TEST_CASE(AStoppedGoal_IsAFailure)
{
	{
		SpaLinkGoal goal(hub);
		BOOST_CHECK(Activities::Reading == hub->SpaLink.Activity);
	}
	BOOST_CHECK(Activities::Failed == hub->SpaLink.Activity);
}

// The app must not change how many Spa Links the panel has.
BOOST_AUTO_TEST_CASE(OnTheCountPage_TheGoalSendsNoArrowKey)
{
	SpaLinkGoal goal(hub);
	bool arrow_on_count_page{ false };
	Run(goal, [this, &arrow_on_count_page](std::uint8_t key)
	{
		const bool is_count_page = page[1].Text.contains("Setup") && !page[1].Text.contains("Button") && page[0].Text.contains("Spa Link");
		arrow_on_count_page |= is_count_page && (static_cast<std::uint8_t>(OneTouchDevice::KeyCommands::Select) != key);
		return key;
	});
	BOOST_CHECK(!arrow_on_count_page);
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// The Spa Switch buttons, against the same simulated controller
//=============================================================================

BOOST_FIXTURE_TEST_SUITE(OneTouchSpaSwitchGoalOnPanel_TestSuite, SpaLinkFixture)

BOOST_AUTO_TEST_CASE(EachFunction_IsSaved_AndNoOtherButtonChanges)
{
	for (const auto& function : Utility::KnownSpaSwitchFunctions())
	{
		auto expected = pool.SpaSwitchButtons();
		expected[{ 2, 3 }] = function;

		SpaSwitchGoal goal(2, 3, function);
		BOOST_CHECK_MESSAGE(GoalStatus::Done == Run(goal), function);
		BOOST_CHECK(pool.SpaSwitchButtons() == expected);
	}
}

BOOST_AUTO_TEST_CASE(AFunctionThatThePanelDoesNotHave_ChangesNothing)
{
	const auto before = pool.SpaSwitchButtons();
	SpaSwitchGoal goal(1, 2, "Waterfall");
	BOOST_CHECK(GoalStatus::Failed == Run(goal));
	BOOST_CHECK(pool.SpaSwitchButtons() == before);
}

BOOST_AUTO_TEST_CASE(WithALostKey_SuccessMeansThatThePanelHasTheFunction)
{
	const auto before = pool.SpaSwitchButtons();
	auto expected = before;
	expected[{ 1, 3 }] = "Pool Light";

	keys.clear();
	SpaSwitchGoal complete(1, 3, "Pool Light");
	BOOST_REQUIRE(GoalStatus::Done == Run(complete));
	const auto key_count = keys.size();

	for (std::size_t lost = 0; lost < key_count; ++lost)
	{
		pool.SpaSwitchButtons() = before;
		std::size_t sent{ 0 };
		SpaSwitchGoal goal(1, 3, "Pool Light");
		const auto status = Run(goal, [&sent, lost](std::uint8_t key) { return (sent++ == lost) ? std::uint8_t{ 0 } : key; });
		BOOST_CHECK_MESSAGE(pool.SpaSwitchButtons() == ((GoalStatus::Done == status) ? expected : before), "key " << lost);
	}
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// The device: when it accepts a request, and what it reads from a page
//=============================================================================

namespace
{
	struct SpaLinkDeviceFixture : public Test::HubLocatorInjector
	{
		SpaLinkDeviceFixture()
		{
			hub->PanelFeatures.spa_link_editing = Kernel::FeatureSwitch::On;
			hub->SpaLink.Functions = { "All OFF", "Spa" };
		}

		std::unique_ptr<OneTouchDevice> MakeDevice(bool emulated)
		{
			return std::make_unique<OneTouchDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(0x40)), *this, emulated);
		}

		std::shared_ptr<Kernel::DataHub> hub{ Find<Kernel::DataHub>() };
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(OneTouchSpaLinkDevice_TestSuite, SpaLinkDeviceFixture)

BOOST_AUTO_TEST_CASE(WithoutTheOption_NothingIsPossible)
{
	hub->PanelFeatures.spa_link_editing = Kernel::FeatureSwitch::Off;
	const auto device = MakeDevice(/*emulated*/ true);

	BOOST_CHECK(!device->CanEditSpaLink());
	BOOST_CHECK(ActuationResult::NotSupported == device->ReadSpaLink());
	BOOST_CHECK(ActuationResult::NotSupported == device->SetSpaLinkButtons({ { 1, "Spa" } }));
	BOOST_CHECK(Activities::Idle == hub->SpaLink.Activity);
}

BOOST_AUTO_TEST_CASE(ARealOneTouch_CannotEdit)
{
	const auto device = MakeDevice(/*emulated*/ false);
	BOOST_CHECK(!device->CanEditSpaLink());
	BOOST_CHECK(ActuationResult::NotSupported == device->ReadSpaLink());
}

BOOST_AUTO_TEST_CASE(Requests_AreChecked_AndRunOneAtATime)
{
	const auto device = MakeDevice(/*emulated*/ true);

	BOOST_CHECK(device->CanEditSpaLink());
	BOOST_CHECK(ActuationResult::InvalidValue == device->SetSpaLinkButtons({}));
	BOOST_CHECK(ActuationResult::InvalidValue == device->SetSpaLinkButtons({ { 9, "Spa" } }));
	BOOST_CHECK(ActuationResult::InvalidValue == device->SetSpaLinkButtons({ { 1, "Waterfall" } }));

	BOOST_CHECK(ActuationResult::Accepted == device->SetSpaLinkButtons({ { 1, "Spa" } }));
	BOOST_CHECK(Activities::Writing == hub->SpaLink.Activity);
	BOOST_CHECK(ActuationResult::Busy == device->ReadSpaLink());
	BOOST_CHECK(Activities::Writing == hub->SpaLink.Activity);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(OneTouchSpaLinkPage_TestSuite, Test::OneTouchDevice)

// The page of a real panel (RS-8 Combo, REV T).
BOOST_AUTO_TEST_CASE(TheListOfButtons_GoesToTheHub)
{
	InitialiseOneTouchDevice();
	DataHub().SpaLink.Buttons[4] = "Swim Jet (2)";
	DataHub().SpaLink.Buttons[7] = "Swim Jet (1)";

	LoadAndSignalTestPage({
		{ 0, "    Spa-Link" },
		{ 1, "  Button Setup" },
		{ 3, "1            Spa" },
		{ 4, "2       Spa Heat" },
		{ 5, "3       Spa Jets" },
		{ 6, "4       Swim Jet" },
		{ 7, "5       Swim Jet" },
		{ 8, "6       Swim Jet" },
		{ 9, "7     Pool Light" },
	});

	const auto& buttons = DataHub().SpaLink.Buttons;
	BOOST_CHECK_EQUAL(buttons.size(), 7u);
	BOOST_CHECK_EQUAL(buttons.at(1), "Spa");
	BOOST_CHECK_EQUAL(buttons.at(4), "Swim Jet (2)");   // the row cannot tell the number, so a known one stays
	BOOST_CHECK_EQUAL(buttons.at(5), "Swim Jet");
	BOOST_CHECK_EQUAL(buttons.at(7), "Pool Light");
}

BOOST_AUTO_TEST_SUITE_END()
