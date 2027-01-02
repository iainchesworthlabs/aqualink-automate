#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <boost/signals2.hpp>
#include <boost/test/unit_test.hpp>

#include "devices/onetouch/onetouch_freeze_goal.h"
#include "devices/onetouch/onetouch_goals.h"
#include "devices/onetouch/onetouch_keypad.h"
#include "jandy/devices/capabilities/actuation_types.h"
#include "jandy/devices/capabilities/panel_set_point_editor.h"
#include "jandy/devices/command_dispatcher.h"
#include "jandy/devices/iaq_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/onetouch_device.h"
#include "jandy/messages/iaq/iaq_message_control_data_response.h"
#include "jandy/messages/jandy_message_ack.h"
#include "jandy/messages/jandy_message_ids.h"
#include "kernel/command_tracker.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"
#include "kernel/panel_set_point.h"
#include "kernel/temperature.h"
#include "navigation/navigator.h"
#include "navigation/onetouch_menu_model.h"
#include "utility/screen_data_page.h"

#include "support/unit_test_hublocatorinjector.h"
#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using Capabilities::ActuationResult;
using Kernel::PanelSetPoint;
using MessageIds = Messages::JandyMessageIds;
using Key = Navigation::NavKeyCommand;

namespace
{
	using Bytes = std::vector<std::uint8_t>;

	constexpr std::uint8_t TOUCH_ADDRESS{ 0x33 };
	constexpr std::uint8_t PAGE_HOME{ 0x01 };
	constexpr std::uint8_t PAGE_MENU{ 0x0f };
	constexpr std::uint8_t PAGE_SETUP{ 0x14 };
	constexpr std::uint8_t PAGE_FREEZE{ 0x11 };
	constexpr std::uint8_t PAGE_TEMPERATURES{ 0x39 };
	constexpr std::uint8_t NO_CURSOR{ Navigation::Navigator::CURSOR_LINE_NONE };

	Kernel::Temperature Fahrenheit(int degrees) { return Kernel::Temperature::ConvertToTemperatureInFahrenheit(degrees); }

	void SetUpPanel(Kernel::DataHub& hub, Kernel::PoolConfigurations configuration)
	{
		hub.SystemTemperatureUnits(Kernel::TemperatureUnits::Fahrenheit);
		hub.PoolConfiguration = configuration;
		hub.PanelFeatures.set_point_editing = Kernel::FeatureSwitch::On;
		hub.PoolTempSetpoint(Fahrenheit(80));
	}

	// The pages of the AqualinkTouch, with the messages of the training emulator (T.0.1). The panel
	// answers the key of a poll before the next poll.
	struct TouchPanelFixture
	{
		explicit TouchPanelFixture(Kernel::PoolConfigurations configuration = Kernel::PoolConfigurations::DualBody_SharedEquipment) :
			hub(harness.DataHub()),
			acks(Messages::JandyMessage_Ack::GetPublisher()->connect([this](std::reference_wrapper<const Messages::JandyMessage_Ack> message) { key = message.get().Command(); })),
			values(Messages::IAQMessage_ControlDataResponse::GetPublisher()->connect([this](std::reference_wrapper<const Messages::IAQMessage_ControlDataResponse> message)
				{
					value.clear();
					message.get().SerializeContents(value);
				}))
		{
			SetUpPanel(*hub, configuration);

			auto owned = std::make_unique<IAQDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(TOUCH_ADDRESS)), harness.HubLocatorRef(), true);
			device = owned.get();
			harness.HubLocatorRef().Find<Kernel::EquipmentHub>()->AddDevice(std::move(owned));
			Open(PAGE_HOME);
			Poll();
			keys.clear();
		}

		void Send(MessageIds id, const Bytes& payload = {})
		{
			harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(TOUCH_ADDRESS, static_cast<std::uint8_t>(id), payload));
		}

		void Button(std::uint8_t index, std::uint8_t state, std::string text)
		{
			Bytes payload{ index, state, 0x00, 0x01 };
			payload.insert(payload.end(), text.begin(), text.end());
			payload.push_back(0x00);
			Send(MessageIds::IAQ_PageButton, payload);
		}

		void Text(int number)
		{
			Bytes payload{ 0x00 };
			for (const char character : std::to_string(number)) { payload.push_back(static_cast<std::uint8_t>(character)); }
			payload.push_back(0x00);
			Send(MessageIds::IAQ_PageMessage, payload);
		}

		void TemperatureButton(std::uint8_t index, int number, std::uint8_t state = 0x00)
		{
			Button(index, state, std::string{ "Temp" } + ((0 == index) ? "1" : "2") + std::string(1, '\0') + std::to_string(number));
		}

		void Open(std::uint8_t id)
		{
			page = id;
			Send(MessageIds::IAQ_PageStart, { id });
			if (PAGE_SETUP == id)
			{
				Button(0x0a, 0x00, "Label Aux");
				if (has_freeze_button) { Button(0x0b, 0x00, std::string{ "Freeze" } + '\0' + "Protection"); }
			}
			else if (PAGE_FREEZE == id)
			{
				Send(MessageIds::IAQ_TableMessage, { 0x00, 0x01, 'F', 'i', 'l', 't', 'e', 'r', ' ', 'P', 'u', 'm', 'p', '\t', 'X', 0x00 });
				Text(freeze);
			}
			else if (PAGE_TEMPERATURES == id)
			{
				TemperatureButton(0x00, 80);
				Button(0x01, 0x00, "");
				TemperatureButton(0x02, second);
			}
			Send(MessageIds::IAQ_PageEnd, { 0x01, 0x12, 0x0b, 0x0d, 0x14 });
		}

		// What the panel does with a key.
		void Answer(std::uint8_t pressed)
		{
			if (0x00 == pressed) { return; }
			keys.push_back(pressed);

			if (0x01 == pressed) { Open(PAGE_HOME); }
			else if (0x02 == pressed) { Open(PAGE_MENU); }
			else if ((PAGE_MENU == page) && (0x15 == pressed)) { Open(PAGE_SETUP); }
			else if ((PAGE_MENU == page) && (0x14 == pressed)) { Open(PAGE_TEMPERATURES); }
			else if ((PAGE_SETUP == page) && (0x1c == pressed)) { Open(PAGE_FREEZE); }
			else if ((PAGE_TEMPERATURES == page) && (0x13 == pressed)) { TemperatureButton(0x02, second, 0x01); Text(second); }
			else if (0x80 == pressed)
			{
				value.clear();
				Send(MessageIds::IAQ_ControlReady);
				BOOST_REQUIRE(value.size() > 3);
				BOOST_CHECK_EQUAL(value.size(), 17u);
				BOOST_CHECK_EQUAL(value[0], '1');
				const int number = std::stoi(std::string{ value.begin() + 1, std::ranges::find(value, 0x00) });
				submitted.push_back(number);
				if (!takes_values) { return; }
				if (PAGE_FREEZE == page) { freeze = number; }
				else { second = number; TemperatureButton(0x02, second); }
			}
		}

		void Poll()
		{
			key = 0x00;
			Send(MessageIds::IAQ_Poll, { 0x00 });
			Answer(key);
		}

		// Until the command has a result.
		Kernel::CommandState Change(PanelSetPoint set_point, std::uint8_t degrees)
		{
			BOOST_REQUIRE(ActuationResult::Accepted == device->ChangePanelSetPoint(set_point, degrees));
			const auto tracker = std::make_shared<Kernel::CommandTracker>();
			const auto id = tracker->Track({ .description = "change", .evidence = [](auto) { return false; }, .evidence_only_after_sent = true });
			device->RecordTrackedCommand("change", "Success", tracker, id);
			for (int poll = 0; poll < 60; ++poll) { Poll(); }
			return tracker->Find(id)->state;
		}

		Test::MockReplayHarness harness;
		std::shared_ptr<Kernel::DataHub> hub;
		IAQDevice* device{ nullptr };
		boost::signals2::scoped_connection acks;
		boost::signals2::scoped_connection values;

		std::uint8_t page{ PAGE_HOME };
		int freeze{ 38 };
		int second{ 60 };
		bool takes_values{ true };
		bool has_freeze_button{ true };
		std::uint8_t key{ 0x00 };
		Bytes value;
		Bytes keys;
		std::vector<int> submitted;
	};

	struct OneBodyTouchPanelFixture : public TouchPanelFixture
	{
		OneBodyTouchPanelFixture() : TouchPanelFixture(Kernel::PoolConfigurations::SingleBody) {}
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TouchPanelSetPoints_TestSuite, TouchPanelFixture)

BOOST_AUTO_TEST_CASE(Freeze_IsSavedOnce_AndReadAgain)
{
	BOOST_CHECK(Kernel::CommandState::Applied == Change(PanelSetPoint::FreezeProtection, 39));

	BOOST_CHECK(submitted == std::vector<int>{ 39 });
	BOOST_CHECK((Bytes{ 0x02, 0x15, 0x1c, 0x80, 0x01, 0x02, 0x15, 0x1c, 0x01 }) == keys);
	BOOST_CHECK_EQUAL(page, PAGE_HOME);
	BOOST_REQUIRE(hub->FreezeProtectPoint().has_value());
	BOOST_CHECK_EQUAL(Kernel::ToPanelDegrees(*hub, hub->FreezeProtectPoint().value()), 39);
}

BOOST_AUTO_TEST_CASE(Freeze_ThePresentValue_IsNotSentAgain)
{
	BOOST_CHECK(Kernel::CommandState::Applied == Change(PanelSetPoint::FreezeProtection, 38));
	BOOST_CHECK(submitted.empty());
	BOOST_CHECK_EQUAL(page, PAGE_HOME);
}

BOOST_AUTO_TEST_CASE(Freeze_AValueThatThePanelIgnores_IsAFailure)
{
	takes_values = false;
	BOOST_CHECK(Kernel::CommandState::Applied != Change(PanelSetPoint::FreezeProtection, 39));
	BOOST_CHECK(submitted == std::vector<int>{ 39 });
	BOOST_CHECK_EQUAL(page, PAGE_HOME);
	BOOST_CHECK(ActuationResult::Accepted == device->ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 39));
}

BOOST_AUTO_TEST_CASE(Freeze_WithoutItsButton_PressesNothingElse)
{
	has_freeze_button = false;
	BOOST_CHECK(Kernel::CommandState::Failed == Change(PanelSetPoint::FreezeProtection, 39));
	BOOST_CHECK(submitted.empty());
	BOOST_CHECK(std::ranges::all_of(keys, [](auto pressed) { return (0x01 == pressed) || (0x02 == pressed) || (0x15 == pressed); }));
}

BOOST_AUTO_TEST_CASE(OnlyWithTheOption_AndOneAtATime)
{
	hub->PanelFeatures.set_point_editing = Kernel::FeatureSwitch::Off;
	BOOST_CHECK(!device->CanChangePanelSetPoint(PanelSetPoint::FreezeProtection));
	BOOST_CHECK(ActuationResult::NotSupported == device->ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 39));

	hub->PanelFeatures.set_point_editing = Kernel::FeatureSwitch::On;
	BOOST_CHECK(ActuationResult::Accepted == device->ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 39));
	BOOST_CHECK(ActuationResult::Busy == device->ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 40));
	BOOST_CHECK(ActuationResult::Busy == device->SetPoolSetpoint(81));
}

BOOST_AUTO_TEST_CASE(ThroughTheDispatcher_TheReportConfirmsIt)
{
	using enum Interfaces::ICommandDispatcher::CommandResult;
	CommandDispatcher dispatcher(hub, harness.HubLocatorRef().Find<Kernel::EquipmentHub>());

	BOOST_CHECK(dispatcher.CanChangePanelSetPoint(PanelSetPoint::FreezeProtection));
	BOOST_CHECK(!dispatcher.CanChangePanelSetPoint(PanelSetPoint::SecondPool));   // a pool with a spa has none
	BOOST_CHECK(InvalidValue == dispatcher.ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 33));
	BOOST_CHECK(InvalidValue == dispatcher.ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 43));
	BOOST_CHECK(DeviceNotFound == dispatcher.ChangePanelSetPoint(PanelSetPoint::SecondPool, 60));

	BOOST_CHECK(Success == dispatcher.ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 42));
	for (int poll = 0; poll < 60; ++poll) { Poll(); }
	BOOST_CHECK_EQUAL(freeze, 42);

	hub->PanelFeatures.set_point_editing = Kernel::FeatureSwitch::Off;
	BOOST_CHECK(!dispatcher.CanChangePanelSetPoint(PanelSetPoint::FreezeProtection));
	BOOST_CHECK(Success != dispatcher.ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 40));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(TouchPanelSecondSetPoint_TestSuite, OneBodyTouchPanelFixture)

BOOST_AUTO_TEST_CASE(Second_IsSelectedByItsName_AndSaved)
{
	BOOST_CHECK(Kernel::CommandState::Applied == Change(PanelSetPoint::SecondPool, 65));
	BOOST_CHECK(submitted == std::vector<int>{ 65 });
	BOOST_CHECK((Bytes{ 0x02, 0x14, 0x13, 0x80, 0x01 }) == keys);
	BOOST_REQUIRE(hub->PoolTempSetpoint2().has_value());
	BOOST_CHECK_EQUAL(Kernel::ToPanelDegrees(*hub, hub->PoolTempSetpoint2().value()), 65);
}

// The panel then shows a message and the old value.
BOOST_AUTO_TEST_CASE(Second_Refused_IsAFailure)
{
	takes_values = false;
	BOOST_CHECK(Kernel::CommandState::Applied != Change(PanelSetPoint::SecondPool, 65));
	BOOST_CHECK(submitted == std::vector<int>{ 65 });
	BOOST_CHECK_EQUAL(second, 60);
	BOOST_REQUIRE(hub->PoolTempSetpoint2().has_value());
	BOOST_CHECK_EQUAL(Kernel::ToPanelDegrees(*hub, hub->PoolTempSetpoint2().value()), 60);
}

// The spa button of other panels is the second set point here.
BOOST_AUTO_TEST_CASE(ASpaSetPoint_ChangesNothing)
{
	BOOST_CHECK(ActuationResult::MappingFailed == device->SetSpaSetpoint(100));
	for (int poll = 0; poll < 10; ++poll) { Poll(); }
	BOOST_CHECK(keys.empty());
}

BOOST_AUTO_TEST_CASE(Range_EndsBelowTheFirstSetPoint)
{
	const auto range = Kernel::RangeOf(PanelSetPoint::SecondPool, *hub);
	BOOST_REQUIRE(range.has_value());
	BOOST_CHECK_EQUAL(range->lowest, 34);
	BOOST_CHECK_EQUAL(range->highest, 79);
	BOOST_CHECK(range->Contains(79) && !range->Contains(80) && !range->Contains(33));

	hub->SystemTemperatureUnits(Kernel::TemperatureUnits::Celsius);
	BOOST_CHECK_EQUAL(Kernel::RangeOf(PanelSetPoint::FreezeProtection, *hub)->highest, 5);
	BOOST_CHECK_EQUAL(Kernel::RangeOf(PanelSetPoint::SecondPool, *hub)->highest, 26);

	hub->PoolConfiguration = Kernel::PoolConfigurations::DualBody_SharedEquipment;
	BOOST_CHECK(!Kernel::RangeOf(PanelSetPoint::SecondPool, *hub).has_value());
}

BOOST_AUTO_TEST_SUITE_END()

namespace
{
	// The OneTouch pages of the training emulator (RS-8 Combo, T.0.1).
	class FreezePanel
	{
	public:
		enum class Page { SystemSetup, Temperature, Equipment };

		void Press(Key key)
		{
			switch (page)
			{
			case Page::SystemSetup:
				if (Key::LineDown == key)    { cursor = (9 == cursor) ? 2 : static_cast<std::uint8_t>(cursor + 1); }
				else if (Key::LineUp == key) { cursor = (2 == cursor) ? 9 : static_cast<std::uint8_t>(cursor - 1); }
				else if (Key::Select == key)
				{
					BOOST_REQUIRE_EQUAL(cursor, 4);
					Open(Page::Temperature);
					shown = saved;
				}
				break;

			case Page::Temperature:
				if (Key::LineUp == key)        { shown = std::min(shown + 1, highest); }
				else if (Key::LineDown == key) { shown = std::max(shown - 1, 34); }
				else if (Key::Back == key)     { Open(Page::SystemSetup); cursor = 4; }
				else if (Key::Select == key)
				{
					if (saves) { saved = shown; }
					++selects;
					Open(Page::Equipment);
				}
				break;

			case Page::Equipment:
				BOOST_REQUIRE(Key::Select != key);   // it changes which equipment is protected
				if (Key::Back == key) { Open(Page::Temperature); shown = saved; }
				break;
			}
		}

		std::array<std::string, 12> Lines() const
		{
			// The value comes one message later than the rest of the page.
			const auto value = (polls_on_page < 2) ? std::string{} : std::format("Temp        {}`F", shown);
			switch (page)
			{
			case Page::SystemSetup:
				return { "  System Setup  ", "", "OneTouch       >", "Label Aux      >", "Freeze Protect >", "Air Temp       >", "Seasonal Adj   >", "Degrees C/F    >", "Daylight Savin >", "Temp Calibrate >", "   ^^ More vv" };
			case Page::Temperature:
				return { " Freeze Protect ", "", "", value, "", "", " Use Arrow Keys ", " to set value.  ", " Press SELECT   ", " to continue.   " };
			default:
				return { " Freeze Protect ", "    Devices     ", "", "Filter Pump    X", "Spa             ", "Aux1            " };
			}
		}

		Page page{ Page::SystemSetup };
		std::uint8_t cursor{ 2 };
		int saved{ 38 };
		int shown{ 38 };
		int highest{ 42 };
		int selects{ 0 };
		bool saves{ true };
		int polls_on_page{ 0 };

	private:
		void Open(Page next) { page = next; polls_on_page = 0; }
	};

	struct FreezeGoalFixture : public Test::HubLocatorInjector
	{
		FreezeGoalFixture() : hub(Find<Kernel::DataHub>())
		{
			SetUpPanel(*hub, Kernel::PoolConfigurations::DualBody_SharedEquipment);
			hub->FreezeProtectPoint(Fahrenheit(38));
		}

		OneTouch::GoalStatus Run(std::uint8_t degrees)
		{
			auto goal = std::make_unique<OneTouch::FreezeProtectionGoal>(hub, degrees);
			std::optional<Key> late_key;
			for (int poll = 0; poll < 1000; ++poll)
			{
				++panel.polls_on_page;
				const auto lines = panel.Lines();
				for (std::size_t line = 0; line < lines.size(); ++line) { page[line].Text = lines[line]; }
				const auto cursor = (FreezePanel::Page::SystemSetup == panel.page) ? panel.cursor : ((FreezePanel::Page::Equipment == panel.page) ? std::uint8_t{ 3 } : NO_CURSOR);
				// The device reads the temperature from the page, also while somebody changes it.
				if ((FreezePanel::Page::Temperature == panel.page) && (panel.polls_on_page >= 2)) { hub->FreezeProtectPoint(Fahrenheit(panel.shown)); }

				navigator.OnStatusMessageReceived();
				OneTouch::KeypadContext ctx{ device_id, page, cursor, navigator };
				const auto status = goal->Step(ctx);
				result_shown = ctx.result_shown;

				// The panel shows the effect of a key only after one more poll.
				if (late_key.has_value()) { panel.Press(late_key.value()); }
				late_key = ctx.emitted_key;
				if (OneTouch::GoalStatus::Running != status)
				{
					if (late_key.has_value()) { panel.Press(late_key.value()); }
					BOOST_CHECK(FreezePanel::Page::SystemSetup == panel.page);
					return status;
				}
			}
			BOOST_FAIL("The goal did not end");
			return OneTouch::GoalStatus::Failed;
		}

		int InHub() const { return Kernel::ToPanelDegrees(*hub, hub->FreezeProtectPoint().value()); }

		std::shared_ptr<Kernel::DataHub> hub;
		FreezePanel panel;
		Navigation::MenuModel model{ Navigation::CreateOneTouchMenuModel() };
		Navigation::Navigator navigator{ model };
		Utility::ScreenDataPage page{ 12 };
		JandyDeviceType device_id{ JandyDeviceId(0x40) };
		bool result_shown{ false };
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(OneTouchFreezeGoal_TestSuite, FreezeGoalFixture)

BOOST_AUTO_TEST_CASE(UpAndDown_SavedOnceEach)
{
	BOOST_CHECK(OneTouch::GoalStatus::Done == Run(42));
	BOOST_CHECK_EQUAL(panel.saved, 42);
	BOOST_CHECK_EQUAL(panel.selects, 1);
	BOOST_CHECK(result_shown);
	BOOST_CHECK_EQUAL(InHub(), 42);

	BOOST_CHECK(OneTouch::GoalStatus::Done == Run(34));
	BOOST_CHECK_EQUAL(panel.saved, 34);
	BOOST_CHECK_EQUAL(panel.selects, 2);
}

BOOST_AUTO_TEST_CASE(ThePresentValue_IsNotSaved)
{
	BOOST_CHECK(OneTouch::GoalStatus::Done == Run(38));
	BOOST_CHECK_EQUAL(panel.selects, 0);
	BOOST_CHECK(result_shown);
}

// The app must not keep the value that was only in the editor.
BOOST_AUTO_TEST_CASE(AValueThatThePanelDoesNotHave_LeavesTheOldOne)
{
	panel.highest = 40;
	BOOST_CHECK(OneTouch::GoalStatus::Failed == Run(42));
	BOOST_CHECK_EQUAL(panel.selects, 0);
	BOOST_CHECK_EQUAL(panel.saved, 38);
	BOOST_CHECK_EQUAL(InHub(), 38);
}

BOOST_AUTO_TEST_CASE(AValueThatThePanelDoesNotSave_IsAFailure)
{
	panel.saves = false;
	BOOST_CHECK(OneTouch::GoalStatus::Failed == Run(40));
	BOOST_CHECK(!result_shown);
	BOOST_CHECK_EQUAL(InHub(), 38);
}

BOOST_AUTO_TEST_CASE(Device_OnlyWithTheOption)
{
	const auto device = std::make_unique<OneTouchDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(0x40)), *this, true);
	BOOST_CHECK(ActuationResult::Accepted == device->ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 39));
	BOOST_CHECK(ActuationResult::Busy == device->ChangePanelSetPoint(PanelSetPoint::SecondPool, 60));

	hub->PanelFeatures.set_point_editing = Kernel::FeatureSwitch::Off;
	BOOST_CHECK(!device->CanChangePanelSetPoint(PanelSetPoint::FreezeProtection));
	BOOST_CHECK(ActuationResult::NotSupported == device->ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 39));
}

// A panel with one body of water first shows a note, and any key closes it without a cursor move.
BOOST_AUTO_TEST_CASE(SecondSetPoint_TheNoteIsClosedFirst)
{
	OneTouch::ValueEditGoal goal(Navigation::PageId::SetTemperature, 3, "Temp2", 61, "second pool setpoint");
	const auto show = [this](const std::array<std::string, 12>& lines) { for (std::size_t line = 0; line < lines.size(); ++line) { page[line].Text = lines[line]; } };
	const auto settings = [](int second) { return std::array<std::string, 12>{ "    Set Temp    ", "", "Temp1       80`F", std::format("Temp2       {}`F", second), "", "Maintain     OFF", "Hours  12AM-12AM" }; };

	bool has_note{ true };
	bool is_editing{ false };
	std::uint8_t cursor{ 2 };
	int second{ 60 };
	std::vector<Key> keys;
	show({ "", "", "     Temp1      ", "", "  must be set   ", "  higher than   ", "", "     Temp2      ", "", "", " press ANY key  ", "  to continue.  " });

	auto status = OneTouch::GoalStatus::Running;
	for (int poll = 0; (poll < 300) && (OneTouch::GoalStatus::Running == status); ++poll)
	{
		page.Highlight((has_note || is_editing) ? NO_CURSOR : cursor);
		page.HighlightChars(3, is_editing ? 0x0a : 0x00, 0x0f, is_editing);
		navigator.OnStatusMessageReceived();
		OneTouch::KeypadContext ctx{ device_id, page, (has_note || is_editing) ? NO_CURSOR : cursor, navigator };
		status = goal.Step(ctx);
		if (!ctx.emitted_key.has_value()) { continue; }

		const auto key = ctx.emitted_key.value();
		keys.push_back(key);
		if (has_note)                         { has_note = false; }
		else if (is_editing)                  { if (Key::LineUp == key) { ++second; } else if (Key::Select == key) { is_editing = false; } }
		else if (Key::LineDown == key)        { ++cursor; }
		else if (Key::Select == key)          { BOOST_REQUIRE_EQUAL(cursor, 3); is_editing = true; }
		show(settings(second));
	}
	BOOST_CHECK(OneTouch::GoalStatus::Done == status);
	BOOST_CHECK_EQUAL(second, 61);
	BOOST_REQUIRE(!keys.empty());
	BOOST_CHECK(Key::LineDown == keys.front());
}

BOOST_AUTO_TEST_SUITE_END()
