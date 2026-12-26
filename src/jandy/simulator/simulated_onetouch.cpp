#include <algorithm>
#include <format>
#include <string_view>
#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "devices/onetouch_device.h"
#include "messages/jandy_message_ids.h"
#include "simulator/simulated_onetouch.h"
#include "utility/spa_switch_assignment.h"

namespace AqualinkAutomate::Simulator
{

	namespace
	{
		using Key = Devices::OneTouchDevice::KeyCommands;
		using Messages::JandyMessageIds;

		constexpr std::uint8_t KEY_BACK{ magic_enum::enum_integer(Key::Back_Or_Select2) };
		constexpr std::uint8_t KEY_SELECT{ magic_enum::enum_integer(Key::Select) };
		constexpr std::uint8_t KEY_DOWN{ magic_enum::enum_integer(Key::LineDown) };
		constexpr std::uint8_t KEY_UP{ magic_enum::enum_integer(Key::LineUp) };

		constexpr std::uint8_t NO_CURSOR{ 0xFF };
		constexpr std::uint8_t LAST_ROW{ 11 };

		constexpr std::chrono::seconds SPLASH_TIME{ 1 };
		constexpr std::chrono::seconds IDLE_PAGE_TIME{ 4 };
		constexpr std::chrono::seconds MENU_TIMEOUT{ 20 };
		constexpr std::chrono::seconds TIME_BETWEEN_KEYS{ 1 };

		// The list of equipment that can have programs.
		constexpr std::uint8_t LIST_FIRST_ROW{ 2 };
		constexpr std::uint8_t LIST_LAST_ROW{ 10 };
		constexpr std::size_t LIST_WINDOW{ LIST_LAST_ROW - LIST_FIRST_ROW + 1 };

		constexpr std::uint8_t ADD_PROGRAM_ROW{ 9 };
		constexpr std::uint8_t DELETE_PROGRAM_ROW{ 10 };
		constexpr std::uint8_t CHANGE_PROGRAM_ROW{ 11 };
		constexpr int PROGRAM_FIELDS{ 5 };   // on hour, on minute, off hour, off minute, days

		constexpr int MINUTES_PER_HOUR{ 60 };
		constexpr int HOURS_PER_DAY{ 24 };

		constexpr std::uint8_t STOP_BOOST_ROW{ 6 };
		constexpr std::uint8_t SPA_SWITCH_FIRST_ROW{ 3 };
		constexpr std::uint8_t SPA_LINK_FIRST_ROW{ 3 };
		constexpr std::size_t SPA_LINK_ROWS{ 7 };

		constexpr std::array<std::string_view, 10> DAYS{ "All Days", "Weekends", "Weekdays", "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

		std::string Centred(std::string_view text)
		{
			return std::format("{:^16}", text);
		}

		std::string Clock12Hour(int minutes)
		{
			const int hour = (minutes / MINUTES_PER_HOUR) % HOURS_PER_DAY;
			const int hour12 = (0 == (hour % 12)) ? 12 : (hour % 12);
			return std::format("{}:{:02} {}", hour12, minutes % MINUTES_PER_HOUR, (hour < 12) ? "AM" : "PM");
		}

		std::string DateRow(const std::tm& time)
		{
			return std::format("  {:02}/{:02}/{:02} {}  ", time.tm_mon + 1, time.tm_mday, time.tm_year % 100, DAYS[static_cast<std::size_t>(time.tm_wday) + 3]);
		}

		std::string TimeRow(const std::tm& time)
		{
			return Centred(Clock12Hour((time.tm_hour * MINUTES_PER_HOUR) + time.tm_min));
		}

		int Wrap(int value, int step, int size)
		{
			return (value + step + size) % size;
		}

		bool IsHeater(Equipment equipment)
		{
			return (Equipment::PoolHeat == equipment) || (Equipment::SpaHeat == equipment);
		}

		Equipment AuxAt(std::size_t index)
		{
			return static_cast<Equipment>(static_cast<std::size_t>(Equipment::Aux1) + index);
		}
	}
	// unnamed namespace

	const std::map<SimulatedOneTouch::Page, SimulatedOneTouch::FixedPage>& SimulatedOneTouch::FixedPages()
	{
		static const std::map<Page, FixedPage> PAGES{
			{ Page::Menu, {
				.Rows = { "      Menu", "Help           >", "Program        >", "Set Temp       >", "Set Time       >", "Set AquaPure   >",
					"Display Light  >", "Lockouts       >", "Password       >", "Program Group  >", "System Setup   >", "   Boost Pool   " },
				.FirstRow = 1, .LastRow = 11,
				.Opens = { { 1, Page::Help }, { 2, Page::ProgramList }, { 3, Page::SetTemperature }, { 4, Page::SetTime }, { 5, Page::SetAquaPure },
					{ 6, Page::DisplayLight }, { 7, Page::Lockouts }, { 8, Page::Password }, { 9, Page::ProgramGroup }, { 10, Page::SystemSetup }, { 11, Page::Boost } },
				.Back = Page::System } },
			{ Page::Help, {
				.Rows = { "      Help", "Choose a topic", "with arrow keys", "and press SELECT", "", "{ Go Back", "", "Keys           >",
					"Service        >", "Diagnostics    >", "About          >", "" },
				.FirstRow = 7, .LastRow = 10,
				.Opens = { { 7, Page::KeyHelp }, { 8, Page::ServiceHelp }, { 9, Page::Sensors }, { 10, Page::About } },
				.Back = Page::Menu } },
			{ Page::KeyHelp, {
				.Rows = { "    Key Help    ", "", "{ Page Up       ", "", "            Up }", "{ Back          ", "", "          Down }", "{ Page Down     ", "", "", "    Continue    " },
				.FirstRow = 11, .LastRow = 11, .Opens = { { 11, Page::Help } }, .Back = Page::Help } },
			{ Page::ServiceHelp, {
				.Rows = { "  Service Help", "", "", "For Service call", "", "Local Service Co", " (XXX) XXX-XXXX ", "", "", "", "", "    Continue    " },
				.FirstRow = 11, .LastRow = 11, .Opens = { { 11, Page::Help } }, .Back = Page::Help } },
			{ Page::About, {
				.Rows = { "", "", "", "", "    B0029221    ", "   RS-8 Combo   ", "", "   REV T.0.1    ", "", "", "", "    Continue    " },
				.FirstRow = 11, .LastRow = 11, .Opens = { { 11, Page::Help } }, .Back = Page::Help } },
			{ Page::Sensors, {
				.Rows = { "Model   B0029221", "Type  RS-8 Combo", "Firmware   T.0.1", "", "", "", "    Sensors", "Water         OK", "Air           OK", "Solar         OK", "", "      Next    " },
				.FirstRow = 11, .LastRow = 11, .Opens = { { 11, Page::Remotes } }, .Back = Page::Help } },
			{ Page::Remotes, {
				.Rows = { "    Remotes", "", "OneTouch       2", "Spa Sw Board   2", "AquaPure       1", "iAquaLink      4", "", "", "", "", "", "    Continue    " },
				.FirstRow = 11, .LastRow = 11, .Opens = { { 11, Page::Errors } }, .Back = Page::Sensors } },
			{ Page::Errors, {
				.Rows = { "     Errors", "", "", "", "", "   No Errors    ", "", "", "", "", "", "    Continue    " },
				.FirstRow = 11, .LastRow = 11, .Opens = { { 11, Page::LinkStatus } }, .Back = Page::Remotes } },
			{ Page::LinkStatus, {
				.Rows = { "iAquaLink Status", "", "MAC    connected", "DHCP       bound", "TCP    connected", "", "", "", "", "", "", "    Continue    " },
				.FirstRow = 11, .LastRow = 11, .Opens = { { 11, Page::LinkSignal } }, .Back = Page::Errors } },
			{ Page::LinkSignal, {
				.Rows = { "iAquaLink RSSI", "", "RSSI: N/A", "", "FW Rev. 4.0.6", "", "", "", "", "", "", "    Continue    " },
				.FirstRow = 11, .LastRow = 11, .Opens = { { 11, Page::Help } }, .Back = Page::LinkStatus } },
			{ Page::SetTime, {
				.Rows = { "    Set Time    ", "", "", "", "", "", "", "Use Arrow Keys", "to set value.", "Then SELECT.", "", "" },
				.FirstRow = 4, .LastRow = 4, .Opens = { { 4, Page::Menu } }, .Back = Page::Menu } },
			{ Page::DisplayLight, {
				.Rows = { " Display Light", "", "", "   Light  ON", "   Light OFF", " 2 Min Timeout", "", "", "", "", "", "" },
				.FirstRow = 3, .LastRow = 5, .Opens = {}, .Back = Page::Menu } },
			{ Page::Lockouts, {
				.Rows = { "    Lockouts", "", "", "", "System      Unlk", "Spa Switch  Unlk", "Spa Link    Unlk", "Devices        >", "", "", "", "" },
				.FirstRow = 4, .LastRow = 7, .Opens = {}, .Back = Page::Menu } },
			{ Page::Password, {
				.Rows = { "Password Protect", "", "System          ", "Spa Switch      ", "Spa Link        ", "Devices        >", "", "Change Password ", "", " Use Arrow Keys ", "   then press   ", "     Select     " },
				.FirstRow = 2, .LastRow = 7, .Opens = {}, .Back = Page::Menu } },
			{ Page::ProgramGroup, {
				.Rows = { " Program Group", "", "    Group A     ", "    Group B     ", "Auto Pgrm Group", "", "  Label Group", "", "Select group   ", "and press SELECT", "", "" },
				.FirstRow = 2, .LastRow = 6, .Opens = {}, .Back = Page::Menu } },
			{ Page::SystemSetup, {
				.Rows = { "  System Setup", "", "OneTouch       >", "Label Aux      >", "AquaPure Hrs   >", "Freeze Protect >", "Air Temp       >", "Degrees C/F    >", "Spa Switch     >", "Spa Link       >", "", "" },
				.FirstRow = 2, .LastRow = 9, .Opens = { { 3, Page::LabelAuxList }, { 8, Page::SpaSwitchCount }, { 9, Page::SpaLinkCount } }, .Back = Page::Menu } },
			{ Page::SpaLinkCount, {
				.Rows = { "    Spa Link", "     Setup", " Please select", " the number of", "   Spa Links", "   you have.", "", "       1", "       2", "       3", "", "" },
				.FirstRow = 7, .LastRow = 9, .Opens = { { 7, Page::SpaLinkButtons } }, .Back = Page::SystemSetup } },
			{ Page::SpaSwitchCount, {
				.Rows = { "   Spa Switch", "     Setup", "", " Number of Spa", " Switches:    2", "", "", "Use Arrow Keys", "to set value.", "Then SELECT.", "", "" },
				.FirstRow = 4, .LastRow = 4, .Opens = { { 4, Page::SpaSwitchButtons } }, .Back = Page::SystemSetup } },
		};
		return PAGES;
	}

	SimulatedOneTouch::SimulatedOneTouch(SimulatedPool& pool) :
		m_Pool(pool)
	{
	}

	void SimulatedOneTouch::Restart(Clock::time_point now)
	{
		m_CursorOnPage.clear();
		m_Queue.clear();
		m_LastKey = now;
		m_PageOpened = now;
		Open(Page::Splash, NO_CURSOR);
	}

	bool SimulatedOneTouch::IsInUse(Clock::time_point now) const
	{
		return (Page::Splash == m_Page) || ((now - m_LastKey) < TIME_BETWEEN_KEYS);
	}

	//=========================================================================
	// Pages and the frames that show them
	//=========================================================================

	void SimulatedOneTouch::Open(Page page, std::uint8_t cursor)
	{
		m_CursorOnPage[m_Page] = m_Cursor;
		m_Page = page;
		m_Cursor = cursor;
		m_IsEditing = false;
		m_IsNewPage = true;
	}

	void SimulatedOneTouch::Return(Page page)
	{
		const auto fixed = FixedPages().find(page);
		const auto first_row = (FixedPages().end() != fixed) ? fixed->second.FirstRow : std::uint8_t{ 9 };
		const auto cursor = m_CursorOnPage.contains(page) ? m_CursorOnPage[page] : first_row;
		Open(page, cursor);
	}

	std::optional<Frame> SimulatedOneTouch::NextFrame(Clock::time_point now)
	{
		if (m_Queue.empty())
		{
			ShowIdlePages(now);
			QueueChanges();
		}
		if (m_Queue.empty())
		{
			return std::nullopt;
		}

		auto frame = std::move(m_Queue.front());
		m_Queue.pop_front();
		return frame;
	}

	void SimulatedOneTouch::ShowIdlePages(Clock::time_point now)
	{
		const auto page_time = now - m_PageOpened;

		if (Page::Splash == m_Page)
		{
			if (page_time >= SPLASH_TIME)
			{
				m_PageOpened = now;
				Open(Page::OneTouchList, 10);
			}
			return;
		}

		// Without keys, the panel closes its menus and shows its home page and the equipment that is
		// on, one after the other.
		const bool is_idle_page = (Page::System == m_Page) || (Page::EquipmentStatus == m_Page);
		if (((now - m_LastKey) < (is_idle_page ? IDLE_PAGE_TIME : MENU_TIMEOUT)) || (page_time < IDLE_PAGE_TIME))
		{
			return;
		}

		m_PageOpened = now;
		if (Page::System == m_Page) { Open(Page::EquipmentStatus, NO_CURSOR); }
		else { Open(Page::System, 9); }
	}

	void SimulatedOneTouch::QueueChanges()
	{
		const auto screen = Draw();

		if (std::exchange(m_IsNewPage, false))
		{
			m_Queue.push_back({ magic_enum::enum_integer(JandyMessageIds::PDA_Clear), { 0x00, 0x00 } });
			m_Sent = {};
		}

		for (std::size_t row = 0; row < SCREEN_ROWS; ++row)
		{
			if (screen.Rows[row] == m_Sent.Rows[row])
			{
				continue;
			}

			const auto text = std::format("{:<16.16}", screen.Rows[row]);
			Frame frame{ magic_enum::enum_integer(JandyMessageIds::MessageLong), { static_cast<std::uint8_t>(row) } };
			frame.Data.insert(frame.Data.end(), text.begin(), text.end());
			m_Queue.push_back(std::move(frame));
		}

		if (screen.Cursor != m_Sent.Cursor)
		{
			m_Queue.push_back({ magic_enum::enum_integer(JandyMessageIds::PDA_Highlight), { screen.Cursor, 0x00, 0x00 } });
		}

		m_Sent = screen;
	}

	SimulatedOneTouch::Screen SimulatedOneTouch::Draw() const
	{
		Screen screen{ .Rows = {}, .Cursor = m_Cursor };
		if (const auto fixed = FixedPages().find(m_Page); FixedPages().end() != fixed)
		{
			screen.Rows = fixed->second.Rows;
		}

		auto& rows = screen.Rows;

		switch (m_Page)
		{
		case Page::Splash:
			rows[4] = "    B0029221    ";
			rows[5] = "   RS-8 Combo   ";
			rows[7] = "   REV T.0.1    ";
			break;

		case Page::System:           DrawSystem(screen); break;
		case Page::EquipmentStatus:  DrawEquipmentStatus(screen); break;
		case Page::EquipmentList:    DrawEquipmentList(screen); break;
		case Page::ProgramList:      DrawProgramList(screen); break;
		case Page::ProgramDetail:    DrawProgramDetail(screen); break;
		case Page::ProgramEditor:    DrawProgramEditor(screen); break;
		case Page::SpaSwitchButtons: DrawSpaSwitchButtons(screen); break;
		case Page::Boost:            DrawBoost(screen); break;

		case Page::OneTouchList:
			rows[2] = "All OFF         ";
			rows[5] = std::format("Spa Mode     {:>3}", m_Pool.IsOn(Equipment::Spa) ? "ON" : "OFF");
			rows[8] = "Clean Mode   OFF";
			rows[11] = "     System";
			break;

		case Page::SetTemperature:
			rows[0] = "    Set Temp    ";
			rows[2] = std::format("Pool Heat   {:>2}`C", (m_IsEditing && (2 == m_Cursor)) ? m_EditedValue : m_Pool.Setpoint(Equipment::PoolHeat));
			rows[3] = std::format("Spa Heat    {:>2}`C", (m_IsEditing && (3 == m_Cursor)) ? m_EditedValue : m_Pool.Setpoint(Equipment::SpaHeat));
			rows[5] = "Maintain    Pool";
			rows[6] = "Hours   9AM- 6PM";
			rows[8] = "Highlight an";
			rows[9] = "item and press";
			rows[10] = "Select";
			break;

		case Page::SetAquaPure:
			rows[0] = "  Set AquaPure  ";
			rows[3] = std::format("Set Pool to:{:>3}%", (m_IsEditing && (3 == m_Cursor)) ? m_EditedValue : m_Pool.ChlorinatorPercent(Equipment::FilterPump));
			rows[4] = std::format(" Set Spa to:{:>3}%", (m_IsEditing && (4 == m_Cursor)) ? m_EditedValue : m_Pool.ChlorinatorPercent(Equipment::Spa));
			break;

		case Page::SetTime:
			rows[3] = DateRow(m_Pool.LocalTime());
			rows[4] = TimeRow(m_Pool.LocalTime());
			break;

		case Page::LabelAuxList:
			rows[0] = "   Label Aux";
			for (std::size_t aux = 0; aux < AUX_COUNT; ++aux)
			{
				rows[LIST_FIRST_ROW + aux] = std::format("Aux{}           >", aux + 1);
			}
			break;

		case Page::LabelAux:
			rows[0] = std::format("   Label Aux{}   ", m_SelectedAux + 1);
			rows[2] = " Current Label";
			rows[3] = Centred(SimulatedPool::Name(AuxAt(m_SelectedAux)));
			break;

		case Page::SpaLinkButtons:
			rows[0] = "    Spa-Link";
			rows[1] = "  Button Setup";
			for (std::size_t row = 0; row < SPA_LINK_ROWS; ++row)
			{
				const auto button = (m_SpaLinkListTop + row) % SimulatedPool::SPA_LINK_BUTTON_COUNT;
				rows[SPA_LINK_FIRST_ROW + row] = std::format("{} {:>14}", button + 1, SimulatedPool::SpaLinkFunctions()[m_Pool.SpaLinkButtons()[button]]);
			}
			rows[10] = "   ^^ More vv";
			break;

		case Page::SpaLinkPicker:
			// From the training emulator, Rev T.0.1.
			rows[0] = "    Spa Link";
			rows[1] = std::format("    Button {}", SelectedSpaLinkButton() + 1);
			for (std::size_t row = 0; row < SPA_LINK_ROWS; ++row)
			{
				rows[SPA_LINK_FIRST_ROW + row] = SimulatedPool::SpaLinkFunctions()[(m_SpaLinkFunctionTop + row) % SimulatedPool::SpaLinkFunctions().size()];
			}
			rows[10] = "   ^^ More vv";
			break;

		case Page::SpaSwitchPicker:
		{
			const auto [switch_number, button_number] = SelectedButton();
			rows[0] = "   Spa Switch";
			rows[1] = std::format("   Button {}:{}", switch_number, button_number);
			rows[3] = Centred(Utility::KnownSpaSwitchFunctions()[m_PickedFunction]);
			rows[7] = "Use Arrow Keys";
			rows[8] = "to set value.";
			rows[9] = "Then SELECT.";
			break;
		}

		default:
			break;
		}

		return screen;
	}

	void SimulatedOneTouch::DrawSystem(Screen& screen) const
	{
		auto& rows = screen.Rows;
		rows[0] = "Jandy AquaLinkRS";
		rows[2] = DateRow(m_Pool.LocalTime());
		rows[3] = TimeRow(m_Pool.LocalTime());

		const auto water = m_Pool.WaterTemperature();
		rows[5] = water.has_value()
			? Centred(std::format("{} {}`C", m_Pool.IsOn(Equipment::Spa) ? "Spa" : "Pool", water.value()))
			: "Filter Pump OFF ";
		rows[6] = Centred(std::format("Air {}`C", m_Pool.AirTemperature()));
		rows[9] = "Equipment ON/OFF";
		rows[10] = "OneTouch  ON/OFF";
		rows[11] = "   Menu / Help  ";
	}

	void SimulatedOneTouch::DrawEquipmentStatus(Screen& screen) const
	{
		screen.Rows[0] = "Equipment Status";
		std::size_t row{ 2 };
		const auto add = [&screen, &row](const std::string& text)
		{
			if (row < SCREEN_ROWS) { screen.Rows[row++] = Centred(text); }
		};

		for (std::size_t i = 0; i < EQUIPMENT_COUNT; ++i)
		{
			const auto equipment = static_cast<Equipment>(i);
			if (!m_Pool.IsOn(equipment) || (Equipment::Spa == equipment))
			{
				continue;
			}
			const bool is_waiting = IsHeater(equipment) && (HeaterState::Enabled == m_Pool.Heater(equipment));
			add(std::format("{}{}", SimulatedPool::Name(equipment), is_waiting ? " ENA" : ""));
		}

		if (const int output = m_Pool.ChlorinatorOutput(); (output > 0) && (output <= SimulatedPool::MAXIMUM_CHLORINATOR_PERCENT))
		{
			add(std::format("AquaPure {}%", output));
			add(std::format("Salt {} PPM", SimulatedPool::SALT_PPM));
		}
	}

	void SimulatedOneTouch::DrawEquipmentList(Screen& screen) const
	{
		for (std::size_t i = 0; i < EQUIPMENT_COUNT; ++i)
		{
			const auto equipment = static_cast<Equipment>(i);
			const std::string_view on_text{ IsHeater(equipment) ? "ENA" : "ON" };
			screen.Rows[i] = std::format("{:<12} {:>3}", SimulatedPool::Name(equipment), m_Pool.IsOn(equipment) ? on_text : "OFF");
		}
		screen.Rows[LAST_ROW] = "     System";
	}

	void SimulatedOneTouch::DrawProgramList(Screen& screen) const
	{
		screen.Rows[0] = "    Program";
		screen.Rows[1] = "    Group A     ";
		for (std::size_t i = 0; i < LIST_WINDOW; ++i)
		{
			screen.Rows[LIST_FIRST_ROW + i] = SimulatedPool::Name(static_cast<Equipment>((m_ProgramListTop + i) % EQUIPMENT_COUNT));
		}
		screen.Rows[LAST_ROW] = "   ^^ More vv";
	}

	void SimulatedOneTouch::DrawProgramDetail(Screen& screen) const
	{
		auto& rows = screen.Rows;
		const auto& programs = m_Pool.Programs(SelectedEquipment());

		rows[0] = Centred(SimulatedPool::Name(SelectedEquipment()));
		if (programs.empty())
		{
			rows[4] = "  No Programs";
			rows[5] = "    Entered";
			rows[ADD_PROGRAM_ROW] = "  Add Program";
			return;
		}

		const auto& program = programs.front();
		rows[2] = std::format("   Pgm 1 of {}   ", programs.size());
		rows[3] = std::format("ON {:>12}", Clock12Hour(program.On));
		rows[4] = std::format("OFF{:>12}", Clock12Hour(program.Off));
		rows[5] = program.Days;
		rows[ADD_PROGRAM_ROW] = "Add      Program";
		rows[DELETE_PROGRAM_ROW] = "Delete   Program";
		rows[CHANGE_PROGRAM_ROW] = "Change   Program";
	}

	void SimulatedOneTouch::DrawProgramEditor(Screen& screen) const
	{
		auto& rows = screen.Rows;
		rows[0] = Centred(SimulatedPool::Name(SelectedEquipment()));
		rows[1] = m_IsNewProgram ? "  New Program" : " Change Program";
		rows[3] = std::format("ON {:>12}", Clock12Hour(m_EditedProgram.On));
		rows[4] = std::format("OFF{:>12}", Clock12Hour(m_EditedProgram.Off));
		rows[5] = m_EditedProgram.Days;
		rows[7] = "Use Arrow Keys";
		rows[8] = "to set value.";
		rows[9] = "Then SELECT.";
	}

	void SimulatedOneTouch::DrawSpaSwitchButtons(Screen& screen) const
	{
		screen.Rows[0] = "   Spa Switch";
		screen.Rows[1] = "  Button Setup";
		std::size_t row{ SPA_SWITCH_FIRST_ROW };
		for (const auto& [button, function] : m_Pool.SpaSwitchButtons())
		{
			screen.Rows[row++] = std::format("{}:{} {:>12}", button.first, button.second, function);
		}
	}

	void SimulatedOneTouch::DrawBoost(Screen& screen) const
	{
		auto& rows = screen.Rows;
		rows[0] = "   Boost Pool   ";

		if (const auto remaining = m_Pool.BoostRemaining(); remaining.has_value())
		{
			rows[2] = " Time Remaining ";
			rows[3] = Centred(std::format("{:%T}", remaining.value()));
			rows[STOP_BOOST_ROW] = "Stop            ";
			return;
		}

		rows[3] = "  Operate the   ";
		rows[4] = " chlorinator at ";
		rows[5] = "      100%      ";
		rows[8] = "  Press SELECT  ";
		rows[9] = "    to start    ";
	}

	//=========================================================================
	// Keys
	//=========================================================================

	void SimulatedOneTouch::OnKey(std::uint8_t key, Clock::time_point now)
	{
		m_LastKey = now;
		m_PageOpened = now;

		if (const auto fixed = FixedPages().find(m_Page); FixedPages().end() != fixed)
		{
			PressOnFixedPage(fixed->second, key);
			return;
		}

		switch (m_Page)
		{
		case Page::Splash:
			break;

		case Page::EquipmentStatus:
			Open(Page::System, 9);
			break;

		case Page::System:
			if (KEY_SELECT != key) { MoveCursor(key, 9, LAST_ROW); }
			else if (9 == m_Cursor) { Open(Page::EquipmentList, 0); }
			else if (10 == m_Cursor) { Open(Page::OneTouchList, 2); }
			else { Open(Page::Menu, 1); }
			break;

		case Page::EquipmentList:    PressOnEquipmentList(key); break;
		case Page::OneTouchList:     PressOnOneTouchList(key); break;
		case Page::ProgramList:      PressOnProgramList(key); break;
		case Page::ProgramDetail:    PressOnProgramDetail(key); break;
		case Page::ProgramEditor:    PressInProgramEditor(key); break;
		case Page::SetTemperature:   [[fallthrough]];
		case Page::SetAquaPure:      PressOnValues(key); break;
		case Page::LabelAuxList:     PressOnLabelAuxList(key); break;
		case Page::SpaSwitchButtons: PressOnSpaSwitchButtons(key); break;
		case Page::SpaSwitchPicker:  PressInSpaSwitchPicker(key); break;
		case Page::SpaLinkButtons:   PressOnSpaLinkButtons(key); break;
		case Page::SpaLinkPicker:    PressInSpaLinkPicker(key); break;
		case Page::Boost:            PressOnBoost(key); break;

		case Page::LabelAux:
			if (KEY_BACK == key) { Return(Page::LabelAuxList); }
			break;

		default:
			break;
		}
	}

	bool SimulatedOneTouch::MoveCursor(std::uint8_t key, std::uint8_t first, std::uint8_t last)
	{
		if ((KEY_DOWN == key) && (m_Cursor < last)) { ++m_Cursor; return true; }
		if ((KEY_UP == key) && (m_Cursor > first)) { --m_Cursor; return true; }
		return false;
	}

	void SimulatedOneTouch::PressOnFixedPage(const FixedPage& page, std::uint8_t key)
	{
		if (KEY_BACK == key)
		{
			Return(page.Back);
			return;
		}
		if (KEY_SELECT != key)
		{
			MoveCursor(key, page.FirstRow, page.LastRow);
			return;
		}

		const auto opens = page.Opens.find(m_Cursor);
		if (page.Opens.end() == opens)
		{
			return;
		}

		const auto next = opens->second;
		if (Page::ProgramList == next) { m_ProgramListTop = 0; }
		if (Page::SpaLinkButtons == next) { m_SpaLinkListTop = 0; }

		if (const auto fixed = FixedPages().find(next); FixedPages().end() != fixed)
		{
			// The last help page goes back to the list of topics.
			if ((Page::Help == next) && (Page::Menu != m_Page)) { Return(next); }
			else { Open(next, fixed->second.FirstRow); }
			return;
		}

		std::uint8_t cursor{ LIST_FIRST_ROW };
		if (Page::Boost == next) { cursor = m_Pool.BoostRemaining().has_value() ? STOP_BOOST_ROW : NO_CURSOR; }
		else if (Page::SetAquaPure == next) { cursor = 3; }
		else if (Page::SpaSwitchButtons == next) { cursor = SPA_SWITCH_FIRST_ROW; }
		else if (Page::SpaLinkButtons == next) { cursor = SPA_LINK_FIRST_ROW; }
		Open(next, cursor);
	}

	void SimulatedOneTouch::PressOnEquipmentList(std::uint8_t key)
	{
		if (KEY_BACK == key)
		{
			Return(Page::System);
		}
		else if (KEY_SELECT != key)
		{
			MoveCursor(key, 0, LAST_ROW);
		}
		else if (LAST_ROW == m_Cursor)
		{
			Return(Page::System);
		}
		else
		{
			const auto equipment = static_cast<Equipment>(m_Cursor);
			m_Pool.Switch(equipment, !m_Pool.IsOn(equipment));
		}
	}

	void SimulatedOneTouch::PressOnOneTouchList(std::uint8_t key)
	{
		if (KEY_BACK == key)
		{
			Return(Page::System);
		}
		else if (KEY_SELECT != key)
		{
			// The cursor stops on the rows with text only.
			static constexpr std::array<std::uint8_t, 4> ROWS{ 2, 5, 8, 11 };
			const auto below = std::ranges::upper_bound(ROWS, m_Cursor);
			const auto here = std::ranges::lower_bound(ROWS, m_Cursor);
			if ((KEY_DOWN == key) && (ROWS.end() != below)) { m_Cursor = *below; }
			if ((KEY_UP == key) && (ROWS.begin() != here)) { m_Cursor = *std::prev(here); }
		}
		else if (2 == m_Cursor)
		{
			m_Pool.AllOff();
		}
		else if (5 == m_Cursor)
		{
			m_Pool.Switch(Equipment::Spa, !m_Pool.IsOn(Equipment::Spa));
		}
		else if (LAST_ROW == m_Cursor)
		{
			Open(Page::System, 9);
		}
	}

	Equipment SimulatedOneTouch::SelectedEquipment() const
	{
		const auto on_list = m_CursorOnPage.find(Page::ProgramList);
		const auto cursor = ((Page::ProgramList == m_Page) || (m_CursorOnPage.end() == on_list)) ? m_Cursor : on_list->second;
		return static_cast<Equipment>((m_ProgramListTop + cursor - LIST_FIRST_ROW) % EQUIPMENT_COUNT);
	}

	void SimulatedOneTouch::PressOnProgramList(std::uint8_t key)
	{
		if (KEY_BACK == key)
		{
			Return(Page::Menu);
		}
		else if (KEY_SELECT == key)
		{
			Open(Page::ProgramDetail, ADD_PROGRAM_ROW);
		}
		else if (!MoveCursor(key, LIST_FIRST_ROW, LIST_LAST_ROW) && ((KEY_DOWN == key) || (KEY_UP == key)))
		{
			// The list scrolls under the cursor, and starts again after its last entry.
			m_ProgramListTop = static_cast<std::size_t>(Wrap(static_cast<int>(m_ProgramListTop), (KEY_DOWN == key) ? 1 : -1, static_cast<int>(EQUIPMENT_COUNT)));
		}
	}

	void SimulatedOneTouch::PressOnProgramDetail(std::uint8_t key)
	{
		auto& programs = m_Pool.Programs(SelectedEquipment());

		if (KEY_BACK == key)
		{
			Return(Page::ProgramList);
		}
		else if (KEY_SELECT != key)
		{
			MoveCursor(key, ADD_PROGRAM_ROW, programs.empty() ? ADD_PROGRAM_ROW : CHANGE_PROGRAM_ROW);
		}
		else if ((DELETE_PROGRAM_ROW == m_Cursor) && !programs.empty())
		{
			programs.erase(programs.begin());
			Open(Page::ProgramDetail, ADD_PROGRAM_ROW);
		}
		else
		{
			m_IsNewProgram = (ADD_PROGRAM_ROW == m_Cursor) || programs.empty();
			m_EditedProgram = m_IsNewProgram ? Program{} : programs.front();
			m_ProgramField = 0;
			Open(Page::ProgramEditor, NO_CURSOR);
		}
	}

	void SimulatedOneTouch::PressInProgramEditor(std::uint8_t key)
	{
		if (KEY_BACK == key)
		{
			Open(Page::ProgramDetail, ADD_PROGRAM_ROW);
			return;
		}
		if (KEY_SELECT == key)
		{
			// Select goes to the next field, and saves after the last one.
			if (++m_ProgramField < PROGRAM_FIELDS)
			{
				return;
			}
			auto& programs = m_Pool.Programs(SelectedEquipment());
			if (m_IsNewProgram) { programs.insert(programs.begin(), m_EditedProgram); }
			else { programs.front() = m_EditedProgram; }
			Open(Page::ProgramDetail, ADD_PROGRAM_ROW);
			return;
		}
		if ((KEY_UP != key) && (KEY_DOWN != key))
		{
			return;
		}

		const int step = (KEY_UP == key) ? 1 : -1;
		auto& time = (m_ProgramField < 2) ? m_EditedProgram.On : m_EditedProgram.Off;

		if ((PROGRAM_FIELDS - 1) == m_ProgramField)
		{
			const auto day = static_cast<int>(std::ranges::find(DAYS, m_EditedProgram.Days) - DAYS.begin());
			m_EditedProgram.Days = DAYS[static_cast<std::size_t>(Wrap(day, step, static_cast<int>(DAYS.size())))];
		}
		else if (0 == (m_ProgramField % 2))
		{
			time = Wrap(time, step * MINUTES_PER_HOUR, HOURS_PER_DAY * MINUTES_PER_HOUR);
		}
		else
		{
			time = ((time / MINUTES_PER_HOUR) * MINUTES_PER_HOUR) + Wrap(time % MINUTES_PER_HOUR, step, MINUTES_PER_HOUR);
		}
	}

	void SimulatedOneTouch::PressOnValues(std::uint8_t key)
	{
		const bool is_temperature = (Page::SetTemperature == m_Page);
		const std::uint8_t first_row{ static_cast<std::uint8_t>(is_temperature ? 2 : 3) };
		const bool is_pool = (first_row == m_Cursor);
		auto& value = is_temperature
			? m_Pool.Setpoint(is_pool ? Equipment::PoolHeat : Equipment::SpaHeat)
			: m_Pool.ChlorinatorPercent(is_pool ? Equipment::FilterPump : Equipment::Spa);

		if (KEY_BACK == key)
		{
			Return(Page::Menu);
		}
		else if (KEY_SELECT == key)
		{
			// The first Select opens the value, and the second one saves it.
			if (std::exchange(m_IsEditing, !m_IsEditing)) { value = m_EditedValue; }
			else { m_EditedValue = value; }
		}
		else if (!m_IsEditing)
		{
			MoveCursor(key, first_row, first_row + 1);
		}
		else if ((KEY_UP == key) || (KEY_DOWN == key))
		{
			const int step = (is_temperature ? 1 : SimulatedPool::CHLORINATOR_STEP) * ((KEY_UP == key) ? 1 : -1);
			m_EditedValue = is_temperature
				? std::clamp(m_EditedValue + step, SimulatedPool::MINIMUM_SETPOINT, SimulatedPool::MAXIMUM_SETPOINT)
				: std::clamp(m_EditedValue + step, 0, SimulatedPool::MAXIMUM_CHLORINATOR_PERCENT);
		}
	}

	void SimulatedOneTouch::PressOnLabelAuxList(std::uint8_t key)
	{
		if (KEY_BACK == key)
		{
			Return(Page::SystemSetup);
		}
		else if (KEY_SELECT == key)
		{
			m_SelectedAux = m_Cursor - LIST_FIRST_ROW;
			Open(Page::LabelAux, 3);
		}
		else
		{
			MoveCursor(key, LIST_FIRST_ROW, LIST_FIRST_ROW + AUX_COUNT - 1);
		}
	}

	std::pair<int, int> SimulatedOneTouch::SelectedButton() const
	{
		const auto on_list = m_CursorOnPage.find(Page::SpaSwitchButtons);
		const auto cursor = ((Page::SpaSwitchButtons == m_Page) || (m_CursorOnPage.end() == on_list)) ? m_Cursor : on_list->second;
		return std::next(m_Pool.SpaSwitchButtons().begin(), cursor - SPA_SWITCH_FIRST_ROW)->first;
	}

	void SimulatedOneTouch::PressOnSpaSwitchButtons(std::uint8_t key)
	{
		if (KEY_BACK == key)
		{
			Return(Page::SystemSetup);
		}
		else if (KEY_SELECT == key)
		{
			const auto& functions = Utility::KnownSpaSwitchFunctions();
			const auto current = std::ranges::find(functions, m_Pool.SpaSwitchButtons()[SelectedButton()]);
			m_PickedFunction = (functions.end() == current) ? 0 : static_cast<std::size_t>(current - functions.begin());
			Open(Page::SpaSwitchPicker, 3);
		}
		else
		{
			MoveCursor(key, SPA_SWITCH_FIRST_ROW, static_cast<std::uint8_t>(SPA_SWITCH_FIRST_ROW + m_Pool.SpaSwitchButtons().size() - 1));
		}
	}

	void SimulatedOneTouch::PressInSpaSwitchPicker(std::uint8_t key)
	{
		const auto& functions = Utility::KnownSpaSwitchFunctions();

		if (KEY_BACK == key)
		{
			Return(Page::SpaSwitchButtons);
		}
		else if (KEY_SELECT == key)
		{
			m_Pool.SpaSwitchButtons()[SelectedButton()] = functions[m_PickedFunction];
			Return(Page::SpaSwitchButtons);
		}
		else if ((KEY_UP == key) || (KEY_DOWN == key))
		{
			m_PickedFunction = static_cast<std::size_t>(Wrap(static_cast<int>(m_PickedFunction), (KEY_UP == key) ? 1 : -1, static_cast<int>(functions.size())));
		}
	}

	std::size_t SimulatedOneTouch::SelectedSpaLinkButton() const
	{
		const auto on_list = m_CursorOnPage.find(Page::SpaLinkButtons);
		const auto cursor = ((Page::SpaLinkButtons == m_Page) || (m_CursorOnPage.end() == on_list)) ? m_Cursor : on_list->second;
		return (m_SpaLinkListTop + cursor - SPA_LINK_FIRST_ROW) % SimulatedPool::SPA_LINK_BUTTON_COUNT;
	}

	void SimulatedOneTouch::PressOnSpaLinkButtons(std::uint8_t key)
	{
		if (KEY_BACK == key)
		{
			Return(Page::SystemSetup);
		}
		else if (KEY_SELECT == key)
		{
			// The page always starts at the first function, also if the button has a different one.
			m_SpaLinkFunctionTop = 0;
			Open(Page::SpaLinkPicker, SPA_LINK_FIRST_ROW);
		}
		else if (!MoveCursor(key, SPA_LINK_FIRST_ROW, SPA_LINK_FIRST_ROW + SPA_LINK_ROWS - 1) && ((KEY_DOWN == key) || (KEY_UP == key)))
		{
			// The list scrolls under the cursor, and starts again after its last button.
			m_SpaLinkListTop = static_cast<std::size_t>(Wrap(static_cast<int>(m_SpaLinkListTop), (KEY_DOWN == key) ? 1 : -1, static_cast<int>(SimulatedPool::SPA_LINK_BUTTON_COUNT)));
		}
	}

	void SimulatedOneTouch::PressInSpaLinkPicker(std::uint8_t key)
	{
		const auto count = SimulatedPool::SpaLinkFunctions().size();

		if (KEY_BACK == key)
		{
			Return(Page::SpaLinkButtons);
		}
		else if (KEY_SELECT == key)
		{
			m_Pool.SpaLinkButtons()[SelectedSpaLinkButton()] = (m_SpaLinkFunctionTop + m_Cursor - SPA_LINK_FIRST_ROW) % count;
			Return(Page::SpaLinkButtons);
		}
		else if (!MoveCursor(key, SPA_LINK_FIRST_ROW, SPA_LINK_FIRST_ROW + SPA_LINK_ROWS - 1) && ((KEY_DOWN == key) || (KEY_UP == key)))
		{
			m_SpaLinkFunctionTop = static_cast<std::size_t>(Wrap(static_cast<int>(m_SpaLinkFunctionTop), (KEY_DOWN == key) ? 1 : -1, static_cast<int>(count)));
		}
	}

	void SimulatedOneTouch::PressOnBoost(std::uint8_t key)
	{
		if (KEY_BACK == key)
		{
			Return(Page::Menu);
		}
		else if (KEY_SELECT == key)
		{
			const bool start = !m_Pool.BoostRemaining().has_value();
			m_Pool.Boost(start);
			Open(Page::Boost, start ? STOP_BOOST_ROW : NO_CURSOR);
		}
	}

}
// namespace AqualinkAutomate::Simulator
