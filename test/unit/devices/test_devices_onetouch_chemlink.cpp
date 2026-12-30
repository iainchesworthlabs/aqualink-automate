#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "devices/onetouch/onetouch_chemlink_goal.h"
#include "devices/onetouch/onetouch_keypad.h"
#include "jandy/devices/capabilities/actuation_types.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/onetouch_device.h"
#include "kernel/chemistry_controller_change.h"
#include "kernel/data_hub.h"
#include "navigation/navigator.h"
#include "navigation/onetouch_menu_model.h"
#include "utility/screen_data_page.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using namespace AqualinkAutomate::Devices::OneTouch;
using enum Kernel::ChemistrySettingIds;

using Capabilities::ActuationResult;
using Key = Navigation::NavKeyCommand;

namespace
{
	constexpr std::uint8_t NO_CURSOR{ Navigation::Navigator::CURSOR_LINE_NONE };

	// The menus of the ChemLink, from recordings of the training emulator (RS-8 Combo, REV T.0.1).
	class ChemlinkPanel
	{
	public:
		enum class Page { SystemSetup, Chemlink, Orp, Ph };

		struct Row
		{
			std::string label;
			std::vector<std::string> values;
			std::size_t value;
		};

		// What the panel sends to the ChemLink.
		struct Write
		{
			Page page;
			std::string row;
			std::string value;
			bool operator==(const Write&) const = default;
		};

		ChemlinkPanel()
		{
			const std::vector<std::string> feed{ "500 mS", "1 Sec", "2 Sec", "3 Sec", "4 Sec", "5 Sec", "10 Sec", "15 Sec", "20 Sec", "30 Sec", "1 Min", "2 Min", "3 Min", "4 Min", "5 Min", "10 Min", "15 Min", "Cont" };
			std::vector<std::string> minutes;
			for (int minute = 1; minute <= 99; ++minute) { minutes.push_back(std::format("{} Min", minute)); }

			orp = {
				{ "Feeder", { "None", "Gran", "Liquid" }, 2 }, { "Feed Tm", feed, 7 }, { "Delay OT", minutes, 44 },
				{ "Set Point", Numbers(200, 900), 55 }, { "HI Alert", Numbers(650, 950), 15 }, { "LOW Alert", Numbers(100, 640), 50 },
				{ "Wait PH", { "No", "Yes" }, 0 }, { "Stop PH", { "No", "Yes" }, 1 }, { "Next Cln", { "Dec 22" }, 0 }
			};
			ph = {
				{ "Feeder", { "None", "Gran", "Liquid" }, 2 }, { "Feed Tm", feed, 7 }, { "Delay OT", minutes, 44 },
				{ "Set Point", Tenths(70, 82), 4 }, { "HI Alert", Tenths(75, 84), 5 }, { "LOW Alert", Tenths(68, 74), 0 },
				{ "Acid/Base", { "Acid", "Base" }, 0 }, { "Next Cln", { "Sep 29" }, 0 }, { "Next Cal", { "Mar 15" }, 0 }, { "Cal at PH", { "7.2" }, 0 }
			};
		}

		void Press(Key key)
		{
			auto* const rows = Rows();
			const auto row = static_cast<std::size_t>(cursor - 2);

			if (is_editing)
			{
				auto& edited = (*rows)[row];
				const auto count = edited.values.size();
				if (Key::LineUp == key)        { shown = (shown + 1) % count; }
				else if (Key::LineDown == key) { shown = (shown + count - 1) % count; }
				else if (Key::Back == key)     { is_editing = false; }
				else if (Key::Select == key)
				{
					edited.value = shown;
					is_editing = false;
					writes.push_back({ page, edited.label, edited.values[shown] });
				}
				return;
			}

			if (Key::Select == key)
			{
				selected.push_back(Lines()[cursor]);
			}
			switch (page)
			{
			case Page::SystemSetup:
				if ((Key::Select == key) && (3 == cursor) && has_chemlink) { Open(Page::Chemlink, 5); }
				else { Move(key, 2, 4); }
				break;

			case Page::Chemlink:
				if (Key::Back == key) { Open(Page::SystemSetup, 3); }
				else if ((Key::Select == key) && (5 == cursor)) { Open(Page::Orp, 2); }
				else if ((Key::Select == key) && (6 == cursor)) { Open(Page::Ph, 2); }
				else { Move(key, 5, 11); }
				break;

			default:
				if (Key::Back == key) { Open(Page::Chemlink, (Page::Orp == page) ? 5 : 6); }
				else if (Key::Select == key)
				{
					is_editing = opens_editor;
					shown = (*rows)[row].value;
				}
				else { Move(key, 2, static_cast<std::uint8_t>(1 + rows->size())); }
				break;
			}
		}

		std::array<std::string, 12> Lines() const
		{
			std::array<std::string, 12> lines;
			switch (page)
			{
			case Page::SystemSetup:
				lines = { "  System Setup  ", "", "Freeze Protect >", has_chemlink ? "ChemLink       >" : "Air Temp       >", "Spa Link       >" };
				break;

			case Page::Chemlink:
				// The panel sends the readings all the time.
				lines = { "   ChemLink 1   ", "", std::format("ORP {:<12}", 740 + (polls_on_page % 3) * 10), " PH 7.0         ", "", "ORP Setup      >", "PH  Setup      >", "",
					"ORP Manual Feed>", "PH  Manual Feed>", "", "Level Switch    " };
				break;

			default:
				lines[0] = (Page::Orp == page) ? "ORP Setup: CL 1 " : " PH Setup: CL 1 ";
				for (std::size_t index = 0; index < Rows()->size(); ++index)
				{
					const auto& row = (*Rows())[index];
					const bool is_edited = is_editing && (index + 2 == cursor);
					// Some lines come first without a value.
					const auto value = (polls_on_page < 2) ? std::string{} : (is_edited ? row.values[shown] : row.values[row.value]);
					lines[index + 2] = std::format("{}{:>{}}", row.label, value, 16 - row.label.size());
				}
				break;
			}
			return lines;
		}

		void Show(Utility::ScreenDataPage& screen, std::uint8_t& screen_cursor)
		{
			++polls_on_page;
			const auto lines = Lines();
			for (std::size_t line = 0; line < lines.size(); ++line) { screen[line].Text = lines[line]; }
			screen_cursor = is_editing ? NO_CURSOR : cursor;
			screen.Highlight(screen_cursor);
			if (is_editing) { screen.HighlightChars(cursor, 0x0a, 0x0f); }
		}

		Row& Orp(const std::string& label) { return *std::ranges::find(orp, label, &Row::label); }
		Row& Ph(const std::string& label) { return *std::ranges::find(ph, label, &Row::label); }

		Page page{ Page::SystemSetup };
		std::uint8_t cursor{ 2 };
		bool is_editing{ false };
		bool has_chemlink{ true };
		bool opens_editor{ true };
		std::vector<Row> orp;
		std::vector<Row> ph;
		std::vector<Write> writes;
		std::vector<std::string> selected;   // the rows on which somebody pressed Select

	private:
		static std::vector<std::string> Numbers(int first, int last)
		{
			std::vector<std::string> values;
			for (int value = first; value <= last; value += 10) { values.push_back(std::to_string(value)); }
			return values;
		}

		static std::vector<std::string> Tenths(int first, int last)
		{
			std::vector<std::string> values;
			for (int value = first; value <= last; ++value) { values.push_back(std::format("{}.{}", value / 10, value % 10)); }
			return values;
		}

		std::vector<Row>* Rows() { return (Page::Orp == page) ? &orp : ((Page::Ph == page) ? &ph : nullptr); }
		const std::vector<Row>* Rows() const { return (Page::Orp == page) ? &orp : ((Page::Ph == page) ? &ph : nullptr); }

		void Open(Page next, std::uint8_t first)
		{
			page = next;
			cursor = first;
			polls_on_page = 0;
		}

		void Move(Key key, std::uint8_t first, std::uint8_t last)
		{
			if (Key::LineDown == key) { cursor = (cursor == last) ? first : static_cast<std::uint8_t>(cursor + 1); }
			if (Key::LineUp == key)   { cursor = (cursor == first) ? last : static_cast<std::uint8_t>(cursor - 1); }
		}

		std::size_t shown{ 0 };
		int polls_on_page{ 0 };
	};

	struct ChemlinkFixture
	{
		GoalStatus Run(const Kernel::ChemistryControllerChange& change)
		{
			ChemlinkGoal goal(change);
			std::optional<Key> key;
			for (int poll = 0; poll < 4000; ++poll)
			{
				// The panel shows the effect of a key only after one more poll.
				if (const auto last = std::exchange(key, std::nullopt); last.has_value())
				{
					late_key = last;
				}
				else if (late_key.has_value())
				{
					panel.Press(late_key.value());
					late_key.reset();
				}
				panel.Show(page, cursor);

				navigator.OnStatusMessageReceived();
				KeypadContext ctx{ device_id, page, cursor, navigator };
				const auto status = goal.Step(ctx);
				if (ctx.command_sent) { ++commands_sent; }
				result_shown = ctx.result_shown;
				if (GoalStatus::Running != status)
				{
					BOOST_CHECK(!panel.is_editing);
					BOOST_CHECK(ChemlinkPanel::Page::SystemSetup == panel.page);
					return status;
				}
				key = ctx.emitted_key;
			}
			BOOST_FAIL("The goal did not end");
			return GoalStatus::Failed;
		}

		using Page = ChemlinkPanel::Page;

		ChemlinkPanel panel;
		Navigation::MenuModel model{ Navigation::CreateOneTouchMenuModel() };
		Navigation::Navigator navigator{ model };
		Utility::ScreenDataPage page{ 12 };
		std::uint8_t cursor{ NO_CURSOR };
		JandyDeviceType device_id{ JandyDeviceId(0x40) };
		std::optional<Key> late_key;
		int commands_sent{ 0 };
		bool result_shown{ false };
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(OneTouchChemlinkGoal_TestSuite, ChemlinkFixture)

BOOST_AUTO_TEST_CASE(OneSetting_IsSavedOnce)
{
	BOOST_REQUIRE(GoalStatus::Done == Run({ { OrpSetpoint, 700 } }));

	BOOST_CHECK(panel.writes == (std::vector<ChemlinkPanel::Write>{ { Page::Orp, "Set Point", "700" } }));
	BOOST_CHECK_EQUAL(commands_sent, 1);
	BOOST_CHECK(!result_shown);   // the message to the ChemLink confirms it, and not the screen
}

BOOST_AUTO_TEST_CASE(AllSettings_OnBothPages)
{
	BOOST_REQUIRE(GoalStatus::Done == Run({
		{ OrpSetpoint, 710 }, { OrpHighAlert, 900 }, { OrpLowAlert, 640 }, { OrpFeedTime, Kernel::CONTINUOUS_FEED }, { OrpDelay, 98 }, { OrpWaitForPh, 1 }, { OrpStopPh, 0 },
		{ PhSetpoint, 76 }, { PhHighAlert, 77 }, { PhLowAlert, 74 }, { PhFeedTime, 500 }, { PhDelay, 1 } }));

	BOOST_CHECK(panel.writes == (std::vector<ChemlinkPanel::Write>{
		{ Page::Orp, "Set Point", "710" }, { Page::Orp, "HI Alert", "900" }, { Page::Orp, "LOW Alert", "640" }, { Page::Orp, "Feed Tm", "Cont" },
		{ Page::Orp, "Delay OT", "98 Min" }, { Page::Orp, "Wait PH", "Yes" }, { Page::Orp, "Stop PH", "No" },
		{ Page::Ph, "Set Point", "7.6" }, { Page::Ph, "HI Alert", "7.7" }, { Page::Ph, "LOW Alert", "7.4" }, { Page::Ph, "Feed Tm", "500 mS" }, { Page::Ph, "Delay OT", "1 Min" } }));
	BOOST_CHECK_EQUAL(commands_sent, 1);

	// The same menus can feed chemicals, change the level switch and calibrate the sensor.
	for (const auto& row : panel.selected)
	{
		BOOST_CHECK_MESSAGE(!row.contains("Manual") && !row.contains("Level") && !row.contains("Cal") && !row.contains("Feeder"), row);
	}
}

BOOST_AUTO_TEST_CASE(AValueThatThePanelHasAlready_IsNotSavedAgain)
{
	BOOST_REQUIRE(GoalStatus::Done == Run({ { PhSetpoint, 74 } }));
	BOOST_CHECK(panel.writes.empty());
	BOOST_CHECK_EQUAL(commands_sent, 0);
	BOOST_CHECK(result_shown);
}

// The app can have an old value, so the goal compares the new one with the page also.
BOOST_AUTO_TEST_CASE(ATargetOutsideItsAlerts_ChangesNothing)
{
	BOOST_CHECK(GoalStatus::Failed == Run({ { OrpSetpoint, 800 } }));
	BOOST_CHECK(GoalStatus::Failed == Run({ { PhHighAlert, 75 }, { PhSetpoint, 78 } }));
	BOOST_CHECK(panel.writes.empty());
	BOOST_CHECK(GoalStatus::Done == Run({ { OrpSetpoint, 800 }, { OrpHighAlert, 850 } }));
}

BOOST_AUTO_TEST_CASE(WithoutAChemlinkOrAnEditor_ItLeavesTheMenus)
{
	panel.has_chemlink = false;
	BOOST_CHECK(GoalStatus::Failed == Run({ { OrpSetpoint, 700 } }));

	panel.has_chemlink = true;
	panel.opens_editor = false;
	BOOST_CHECK(GoalStatus::Failed == Run({ { OrpSetpoint, 700 } }));
	BOOST_CHECK(panel.writes.empty());
}

// The panel does not have the new value in its list, so the goal must not go round for ever or save another.
BOOST_AUTO_TEST_CASE(AValueThatThePanelDoesNotHave_IsNotSaved)
{
	std::erase(panel.Ph("Set Point").values, "7.6");
	BOOST_CHECK(GoalStatus::Failed == Run({ { PhSetpoint, 76 } }));
	BOOST_CHECK(panel.writes.empty());
}

// The messages of a recording of the emulator, in their order. The goal must press the same keys as the
// person who made the change.
BOOST_AUTO_TEST_CASE(Recording_OfOneChange_GivesTheSameKeys)
{
	struct Message
	{
		std::uint8_t line;
		std::string text;
	};
	struct Step
	{
		std::vector<Message> messages;
		std::optional<std::uint8_t> new_cursor;
		std::optional<bool> highlight;   // of the value on line 5
		std::optional<Key> key;          // the answer
	};

	const std::vector<Message> clear{ { 0xFF, "" } };
	const auto page_of = [&clear](std::vector<Message> lines) { lines.insert(lines.begin(), clear.begin(), clear.end()); return lines; };
	const auto set_point = [](int value) { return std::vector<Message>{ { 5, std::format("Set Point    {}", value) } }; };

	const std::vector<Step> recording{
		{ page_of({ { 0, "  System Setup" }, { 10, "   ^^ More vv" }, { 2, "ChemLink       >" }, { 3, "Var Speed Pump >" }, { 4, "Smart JVA      >" }, { 5, "Cover-Pools    >" },
			{ 6, "About          >" }, { 7, "OneTouch       >" }, { 8, "Label Aux      >" }, { 9, "Freeze Protect >" } }), 2, {}, Key::Select },
		{ page_of({ { 5, "ORP Setup      >" }, { 6, "PH  Setup      >" }, { 8, "ORP Manual Feed>" }, { 9, "PH  Manual Feed>" }, { 11, "Level Switch    " } }), 5, {}, {} },
		{ { { 0, "   ChemLink 1   " }, { 2, "ORP 650         " }, { 3, " PH 7.0         " } }, {}, {}, Key::Select },
		{ page_of({ { 2, "Feeder" }, { 3, "Feed Tm" }, { 4, "Delay OT" }, { 5, "Set Point" }, { 6, "HI Alert" }, { 7, "LOW Alert" }, { 8, "Wait PH" }, { 9, "Stop PH" }, { 10, "Next Cln" } }), 2, {}, {} },
		{ { { 0, "ORP Setup: CL 1 " }, { 2, "Feeder    Liquid" }, { 3, "Feed Tm   15 Sec" }, { 4, "Delay OT  45 Min" }, { 5, "Set Point    650" }, { 6, "HI Alert     800" }, { 7, "LOW Alert    600" },
			{ 8, "Wait PH       No" }, { 9, "Stop PH      Yes" }, { 10, "Next Cln  Dec 22" } }, {}, {}, Key::LineDown },
		{ {}, 3, {}, Key::LineDown },
		{ {}, 4, {}, Key::LineDown },
		{ {}, 5, {}, Key::Select },
		{ {}, NO_CURSOR, true, Key::LineUp },
		{ set_point(660), {}, {}, Key::LineUp },
		{ set_point(670), {}, {}, Key::LineUp },
		{ set_point(680), {}, {}, Key::LineUp },
		{ set_point(690), {}, {}, Key::LineUp },
		{ set_point(700), {}, {}, Key::Select },
		{ {}, 5, false, Key::Back },
		{ page_of({ { 5, "ORP Setup      >" }, { 6, "PH  Setup      >" }, { 8, "ORP Manual Feed>" }, { 9, "PH  Manual Feed>" }, { 11, "Level Switch    " }, { 0, "   ChemLink 1   " }, { 2, "ORP 700         " },
			{ 3, " PH 7.0         " } }), 5, {}, Key::Back },
		{ page_of({ { 0, "  System Setup" }, { 10, "   ^^ More vv" }, { 2, "ChemLink       >" } }), 2, {}, {} }
	};

	ChemlinkGoal goal({ { OrpSetpoint, 700 } });
	auto status = GoalStatus::Running;
	std::optional<Key> key;
	const auto poll = [&]()
	{
		navigator.OnStatusMessageReceived();
		KeypadContext ctx{ device_id, page, cursor, navigator };
		status = goal.Step(ctx);
		key = ctx.emitted_key;
	};

	for (std::size_t number = 0; number < recording.size(); ++number)
	{
		const auto& step = recording[number];
		for (const auto& message : step.messages)
		{
			if (0xFF == message.line) { page.Clear(); cursor = NO_CURSOR; }
			else { page[message.line].Text = message.text; }
		}
		if (step.new_cursor.has_value()) { cursor = step.new_cursor.value(); page.Highlight(cursor); }
		if (step.highlight.has_value()) { page.HighlightChars(5, step.highlight.value() ? 0x0a : 0x00, 0x0f, step.highlight.value()); }

		// One poll can come between two parts of a page.
		poll();
		for (int count = 0; step.key.has_value() && !key.has_value() && (count < 20); ++count) { poll(); }
		BOOST_REQUIRE_MESSAGE(key == step.key, "step " << number);
	}
	for (int count = 0; (GoalStatus::Running == status) && (count < 20); ++count) { poll(); }
	BOOST_CHECK(GoalStatus::Done == status);
}

BOOST_AUTO_TEST_CASE(Limits_ArePerPart)
{
	const Kernel::ChemistryControllerChange present{ { OrpSetpoint, 750 }, { OrpHighAlert, 700 }, { OrpLowAlert, 600 }, { PhSetpoint, 74 }, { PhHighAlert, 80 }, { PhLowAlert, 60 } };

	BOOST_CHECK(Kernel::KeepsTargetBetweenAlerts(present, { { PhSetpoint, 79 } }));
	BOOST_CHECK(!Kernel::KeepsTargetBetweenAlerts(present, { { PhSetpoint, 80 } }));
	BOOST_CHECK(!Kernel::KeepsTargetBetweenAlerts(present, { { PhLowAlert, 74 } }));
	BOOST_CHECK(Kernel::KeepsTargetBetweenAlerts(present, { { PhSetpoint, 81 }, { PhHighAlert, 82 } }));
	BOOST_CHECK(Kernel::KeepsTargetBetweenAlerts(present, { { OrpDelay, 5 } }));   // it was not correct before
	BOOST_CHECK(!Kernel::KeepsTargetBetweenAlerts(present, { { OrpSetpoint, 710 } }));
	BOOST_CHECK(Kernel::KeepsTargetBetweenAlerts({}, { { OrpSetpoint, 710 } }));
	BOOST_CHECK(!Kernel::KeepsTargetBetweenAlerts({}, { { OrpHighAlert, 650 }, { OrpSetpoint, 710 } }));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(OneTouchChemlinkDevice_TestSuite, Test::HubLocatorInjector)

BOOST_AUTO_TEST_CASE(OnlyWithTheOptionAndAChemlink)
{
	const auto hub = Find<Kernel::DataHub>();
	const auto device = std::make_unique<OneTouchDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(0x40)), *this, /*emulated*/ true);
	const Kernel::ChemistryControllerChange change{ { PhSetpoint, 76 } };

	hub->ChemistryController(Kernel::ChemistryControllerSettings{ .Ph = Kernel::PhControlSettings{ .SetpointTenths = 74 } });
	BOOST_CHECK(!device->CanChangeChemistryController());
	BOOST_CHECK(ActuationResult::NotSupported == device->ChangeChemistryController(change));

	hub->PanelFeatures.chemlink_editing = Kernel::FeatureSwitch::On;
	hub->ChemistryController(std::nullopt);
	BOOST_CHECK(!device->CanChangeChemistryController());

	hub->ChemistryController(Kernel::ChemistryControllerSettings{ .Ph = Kernel::PhControlSettings{ .SetpointTenths = 74 } });
	BOOST_CHECK(device->CanChangeChemistryController());
	BOOST_CHECK(ActuationResult::Accepted == device->ChangeChemistryController(change));
	BOOST_CHECK(ActuationResult::Busy == device->ChangeChemistryController(change));
}

BOOST_AUTO_TEST_SUITE_END()
