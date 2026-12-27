#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <boost/signals2.hpp>

#include "jandy/devices/onetouch_device.h"
#include "jandy/messages/jandy_message_ack.h"
#include "jandy/messages/jandy_message_message_long.h"
#include "jandy/messages/jandy_message_status.h"
#include "jandy/messages/pda/pda_message_clear.h"
#include "jandy/messages/pda/pda_message_highlight.h"
#include "jandy/messages/pda/pda_message_highlight_chars.h"
#include "jandy/messages/pda/pda_message_shiftlines.h"

namespace AqualinkAutomate::Test
{

	//=========================================================================
	// A stand-in for the master's side of a OneTouch: it answers each key with the frames a real
	// panel sends (clear, text lines, highlight, scroll) and then polls again.
	//
	// The Menu, Program list, program pages and Program Group page follow a recording
	// of an RS-8 Combo, REV T.0.1 (docs/onetouch_schedule_protocol.md): the order of the frames, the text and its padding, the
	// list that scrolls under a cursor parked on row 10 and starts again after its last entry, and
	// the list that keeps its place after Back. As there, a poll follows only when the frames that
	// answer the last key are complete.
	//
	// Not recorded, so chosen here: what a list of nine entries or fewer does at its end (see
	// ShortListEnds) and how a panel pages between two programs of one device (it does not here).
	//=========================================================================
	class OneTouchPanelSimulator
	{
		inline static const std::vector<uint8_t> STALE_E{ 0x00, 0x00, 'e' };

	public:
		using Keys = Devices::OneTouchDevice::KeyCommands;

		struct Program
		{
			int on{ 13 * 60 };      // minutes after midnight
			int off{ 13 * 60 };
			std::string days{ "All Days" };

			bool operator==(const Program&) const = default;
		};

		struct Equipment
		{
			std::string name;
			std::vector<Program> programs;
		};

		enum class ShortListEnds { Stops, StartsAgain };
		enum class Page { System, Menu, ProgramList, ProgramDetail, Editor, ProgramGroup, SetAquapure, SetTime };

		explicit OneTouchPanelSimulator(std::vector<Equipment> equipment, ShortListEnds short_list_ends = ShortListEnds::Stops) :
			equipment(std::move(equipment)),
			m_ShortListEnds(short_list_ends),
			m_Connection(Messages::JandyMessage_Ack::GetPublisher()->connect(
				[this](std::reference_wrapper<const Messages::JandyMessage_Ack> ack)
				{
					if (0x00 != ack.get().Command()) { m_Key = static_cast<Keys>(ack.get().Command()); }
				}))
		{
		}

		// The equipment list of the recorded panel, with the programs it held.
		static std::vector<Equipment> RecordedPanel()
		{
			const Program daytime{ .on = 11 * 60, .off = 15 * 60, .days = "All Days" };
			return {
				{ "Filter Pump", { daytime } }, { "Spa", {} }, { "Pool Heat", {} }, { "Spa Heat", {} }, { "Solar Heat", {} },
				{ "Spa Jets", {} }, { "Swim Jet", {} }, { "Swim Jet", {} }, { "Swim Jet", {} }, { "Pool Light", {} },
				{ "Air Blower", {} }, { "Spillway", { daytime } }, { "Spa Mode", {} }, { "Clean Mode", {} }, { "OneTouch 4", {} },
			};
		}

		void ShowSystemPage()
		{
			page = Page::System;
			Clear();
			Text(9, "Equipment ON/OFF");
			Text(10, "OneTouch  ON/OFF");
			Text(11, "   Menu / Help  ");
			Text(0, "Jandy AquaLinkRS");
			Text(2, "  12/25/26 Fri  ");
			Text(3, "    9:16 AM     ");
			Text(5, "Filter Pump OFF ");
			Text(6, "    Air 20`C    ");
			Highlight(9);
		}

		// One master poll: collect the key in the device's answer, then act on it.
		void Poll()
		{
			m_Key = Keys::NoKeyCommand;
			Messages::JandyMessage_Status status;
			status.Signal_MessageWasReceived();

			const auto key = std::exchange(m_Key, Keys::NoKeyCommand);
			if (Keys::NoKeyCommand == key) { return; }
			keys.push_back(key);
			if ((0 != drop_every) && (0 == (keys.size() % drop_every))) { return; }
			Press(key);
		}

		void Poll(std::size_t count) { for (std::size_t i = 0; i < count; ++i) { Poll(); } }

	public:
		std::vector<Equipment> equipment;
		std::string group{ "    Group A     " };
		Page page{ Page::System };
		std::vector<Keys> keys;          // every key the device pressed
		std::size_t drop_every{ 0 };     // lose every n-th key (0 = none)
		bool chlorinator_on{ true };     // without power the menu has no Set AquaPure and Boost Pool rows
		std::size_t set_time_opened{ 0 };
		std::array<int, 5> clock{ 12, 25, 26, 15, 19 };   // month, day, year, hour, minute
		std::optional<std::size_t> clock_field_stuck;     // Select does not leave this field

	private:
		static constexpr uint8_t FIRST_ROW{ 2 };
		static constexpr uint8_t LAST_ROW{ 10 };
		static constexpr std::size_t WINDOW{ LAST_ROW - FIRST_ROW + 1 };

		bool Scrolls() const { return equipment.size() > WINDOW; }
		std::size_t RowCount() const { return std::min(equipment.size(), WINDOW); }
		// The entry under the list cursor, or the one whose program pages are open.
		Equipment& Selected()
		{
			const auto row = (Page::ProgramList == page) ? m_Cursor : m_ListCursor;
			return equipment[(m_Top + row - FIRST_ROW) % equipment.size()];
		}

		void Press(Keys key)
		{
			switch (page)
			{
			case Page::System:        PressOnSystem(key); break;
			case Page::Menu:          PressOnMenu(key); break;
			case Page::ProgramList:   PressOnList(key); break;
			case Page::ProgramDetail: PressOnDetail(key); break;
			case Page::Editor:        PressInEditor(key); break;
			case Page::ProgramGroup:
			case Page::SetAquapure:   if (Keys::Back_Or_Select2 == key) { ShowMenu(FirstMenuRow()); } break;
			case Page::SetTime:       PressOnSetTime(key); break;
			}
		}

		void MoveCursor(Keys key, uint8_t first, uint8_t last)
		{
			if ((Keys::LineDown == key) && (m_Cursor < last)) { Highlight(m_Cursor + 1); }
			if ((Keys::LineUp == key) && (m_Cursor > first)) { Highlight(m_Cursor - 1); }
		}

		void PressOnSystem(Keys key)
		{
			if ((Keys::Select == key) && (11 == m_Cursor)) { ShowMenu(FirstMenuRow()); return; }
			MoveCursor(key, 9, 11);
		}

		void PressOnMenu(Keys key)
		{
			if (Keys::Back_Or_Select2 == key) { ShowSystemPage(); return; }
			if (Keys::Select == key)
			{
				const auto item = MenuRows()[m_Cursor];
				if (item.starts_with("Program  ")) { m_Top = 0; ShowList(FIRST_ROW); }
				else if (item.starts_with("Program Group")) { ShowGroups(); }
				else if (item.starts_with("Set AquaPure")) { ShowSetAquapure(); }
				else if (item.starts_with("Set Time")) { ShowSetTime(); }
				return;
			}
			MoveCursor(key, FirstMenuRow(), chlorinator_on ? 11 : 10);
		}

		void PressOnList(Keys key)
		{
			const auto last_row = static_cast<uint8_t>(FIRST_ROW + RowCount() - 1);
			if (Keys::Back_Or_Select2 == key) { ShowMenu(FirstMenuRow() + 1); }
			else if (Keys::Select == key) { ShowDetail(); }
			else if ((Keys::LineDown == key) && (m_Cursor == last_row))
			{
				if (Scrolls())
				{
					m_Top = (m_Top + 1) % equipment.size();
					Shift(-1);
					Text(LAST_ROW, Selected().name);
				}
				else if (ShortListEnds::StartsAgain == m_ShortListEnds) { Highlight(FIRST_ROW); }
			}
			else if ((Keys::LineUp == key) && (FIRST_ROW == m_Cursor) && Scrolls())
			{
				m_Top = (m_Top + equipment.size() - 1) % equipment.size();
				Shift(1);
				Text(FIRST_ROW, Selected().name);
			}
			else { MoveCursor(key, FIRST_ROW, last_row); }
		}

		void PressOnDetail(Keys key)
		{
			auto& programs = Selected().programs;
			if (Keys::Back_Or_Select2 == key) { ShowList(m_ListCursor); }
			else if ((Keys::Select == key) && (9 == m_Cursor)) { m_Adding = true; m_Draft = {}; ShowEditor(); }
			else if ((Keys::Select == key) && (10 == m_Cursor)) { programs.erase(programs.begin()); ShowDetail(); }
			else if ((Keys::Select == key) && (11 == m_Cursor)) { m_Adding = false; m_Draft = programs.front(); ShowEditor(); }
			else if (!programs.empty()) { MoveCursor(key, 9, 11); }
		}

		// Five fields: on hour, on minute, off hour, off minute, days. Select goes to the next one
		// and saves after the last one.
		void PressInEditor(Keys key)
		{
			if (Keys::Back_Or_Select2 == key) { ShowDetail(); return; }
			if (Keys::Select == key)
			{
				if (++m_Field < 5) { return; }
				auto& programs = Selected().programs;
				if (m_Adding) { programs.insert(programs.begin(), m_Draft); }
				else { programs.front() = m_Draft; }
				ShowDetail();
				return;
			}

			const int step = (Keys::LineUp == key) ? 1 : -1;
			auto& time = (m_Field < 2) ? m_Draft.on : m_Draft.off;
			if (4 == m_Field)
			{
				static const std::vector<std::string> wheel{ "All Days", "Weekends", "Weekdays", "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
				const auto at = std::ranges::find(wheel, m_Draft.days) - wheel.begin();
				m_Draft.days = wheel[(at + step + std::ssize(wheel)) % std::ssize(wheel)];
				Text(5, m_Draft.days);
			}
			else if (0 == (m_Field % 2)) { time = (time + (step * 60) + (24 * 60)) % (24 * 60); }
			else { time = ((time / 60) * 60) + (((time % 60) + step + 60) % 60); }

			if (m_Field < 2) { Text(3, TimeRow("ON ", m_Draft.on)); }
			else if (m_Field < 4) { Text(4, TimeRow("OFF", m_Draft.off)); }
		}

		// Both menus follow recordings of the same panel. Without the chlorinator, the rows above
		// Set AquaPure move down one line, so Set Time takes the line of Set AquaPure.
		const std::vector<std::string>& MenuRows() const
		{
			static const std::vector<std::string> with_chlorinator{ "      Menu", "Help           >", "Program        >", "Set Temp       >",
				"Set Time       >", "Set AquaPure   >", "Display Light  >", "Lockouts       >", "Password       >",
				"Program Group  >", "System Setup   >", "   Boost Pool   " };
			static const std::vector<std::string> without_chlorinator{ "      Menu", "", "Help           >", "Program        >", "Set Temp       >",
				"Set Time       >", "Display Light  >", "Lockouts       >", "Password       >",
				"Program Group  >", "System Setup   >", "" };
			return chlorinator_on ? with_chlorinator : without_chlorinator;
		}

		uint8_t FirstMenuRow() const { return chlorinator_on ? 1 : 2; }

		void ShowMenu(uint8_t cursor)
		{
			page = Page::Menu;
			Clear();
			const auto& rows = MenuRows();
			for (std::size_t i = 0; i < rows.size(); ++i)
			{
				if (!rows[i].empty()) { Text(static_cast<uint8_t>(i), rows[i]); }
			}
			Highlight(cursor);
		}

		void ShowSetAquapure()
		{
			page = Page::SetAquapure;
			Clear();
			Text(0, "  Set AquaPure  ");
			Text(3, "Set Pool to: 45%");
			Text(4, " Set Spa to: 50%");
			Highlight(3);
		}

		void ShowSetTime()
		{
			page = Page::SetTime;
			++set_time_opened;
			Clear();
			Text(0, "    Set Time    ");
			Text(7, "Use Arrow Keys");
			Text(8, "to set value.", STALE_E);
			Text(9, "Then SELECT.", { 0x00, 0x00, 0x00, 'e' });
			m_ClockDraft = clock;
			m_ClockField = 0;
			ShowClockDraft();
		}

		// The recording shows the page as it opens, with the highlight on the month. The places of the
		// other highlights, and what the last Select does, come from the notes of the AqualinkD project.
		void ShowClockDraft()
		{
			const auto [month, day, year, hour, minute] = m_ClockDraft;
			Text(3, std::format("  {:02}/{:02}/{:02} Fri  ", month, day, year));
			Text(4, std::format("    {:>2}:{:02} {}    ", (0 == (hour % 12)) ? 12 : (hour % 12), minute, (hour < 12) ? "AM" : "PM"));
			HighlightChars(3, 2, 9, false);
			HighlightChars(4, 2, 9, false);

			static constexpr std::array<std::array<uint8_t, 3>, 5> PLACES{ { { 3, 2, 3 }, { 3, 5, 6 }, { 3, 8, 9 }, { 4, 4, 5 }, { 4, 7, 8 } } };
			const auto& place = PLACES[m_ClockField];
			HighlightChars(place[0], place[1], place[2], true);
		}

		void PressOnSetTime(Keys key)
		{
			if (Keys::Back_Or_Select2 == key) { ShowMenu(FirstMenuRow()); return; }
			if (Keys::Select == key)
			{
				if (clock_field_stuck == m_ClockField) { return; }
				if (++m_ClockField < 5) { ShowClockDraft(); return; }
				m_ClockField = 0;
				clock = m_ClockDraft;
				ShowMenu(FirstMenuRow());
				return;
			}

			static constexpr std::array<int, 5> LOWEST{ 1, 1, 0, 0, 0 };
			static constexpr std::array<int, 5> COUNT{ 12, 31, 100, 24, 60 };
			const int step = (Keys::LineUp == key) ? 1 : -1;
			auto& value = m_ClockDraft[m_ClockField];
			value = LOWEST[m_ClockField] + ((value - LOWEST[m_ClockField] + step + COUNT[m_ClockField]) % COUNT[m_ClockField]);
			ShowClockDraft();
		}

		void HighlightChars(uint8_t line, uint8_t first, uint8_t last, bool on)
		{
			const std::vector<uint8_t> frame{ 0x10, 0x02, 0x00, 0x10, line, first, last, static_cast<uint8_t>(on ? 1 : 0), 0x00, 0x10, 0x03 };
			Messages::PDAMessage_HighlightChars message;
			message.DeserializeContents(frame);
			message.Signal_MessageWasReceived();
		}

		void ShowList(uint8_t cursor)
		{
			page = Page::ProgramList;
			Clear();
			Text(0, "    Program");
			for (std::size_t i = 0; i < RowCount(); ++i)
			{
				Text(static_cast<uint8_t>(FIRST_ROW + i), equipment[(m_Top + i) % equipment.size()].name);
			}
			if (Scrolls()) { Text(11, "   ^^ More __"); }
			Text(1, group);
			Highlight(cursor);
		}

		void ShowDetail()
		{
			if (Page::ProgramList == page) { m_ListCursor = m_Cursor; }
			const auto selected = Selected();

			page = Page::ProgramDetail;
			Clear();
			if (selected.programs.empty())
			{
				Text(4, "  No Programs", STALE_E);
				Text(5, "    Entered", { 0x00, 0x20, 0x20, 'A', 'd' });
				Text(9, "  Add Program", STALE_E);
				Highlight(9);
				Text(0, Centred(selected.name));
			}
			else
			{
				const auto& program = selected.programs.front();
				Text(9, "Add      Program");
				Text(10, "Delete   Program");
				Text(11, "Change   Program");
				Highlight(9);
				Text(0, Centred(selected.name));
				Text(2, std::format("   Pgm 1 of {}   ", selected.programs.size()));
				Text(3, TimeRow("ON ", program.on));
				Text(4, TimeRow("OFF", program.off));
				Text(5, std::format("{:<16}", program.days));
			}
		}

		void ShowEditor()
		{
			page = Page::Editor;
			m_Field = 0;
			Highlight(0xFF);
			if (m_Adding) { Text(1, "  New Program", STALE_E); }
			else { Text(1, " Change Program"); }
			Text(2, "");
			Text(6, "");
			Text(7, "Use Arrow Keys");
			Text(8, "to set value.", STALE_E);
			Text(9, "Then SELECT.", { 0x00, 0x00, 0x00, 'e' });
			Text(10, "                ");
			Text(11, "                ");
			Text(3, TimeRow("ON ", m_Draft.on));
			Text(4, TimeRow("OFF", m_Draft.off));
			Text(5, std::format("{:<16}", m_Draft.days));
		}

		void ShowGroups()
		{
			page = Page::ProgramGroup;
			Clear();
			Text(0, " Program Group");
			Text(2, " ");
			Text(3, " ");
			Text(4, "Auto Pgrm Group");
			Text(6, "  Label Group", STALE_E);
			Text(2, "    Group A     ");
			Text(3, "    Group B     ");
			Text(0, " Program Group");
			Text(8, "Select group   ");
			Text(9, "and press SELECT");
			Highlight(2);
		}

		static std::string Centred(const std::string& text) { return std::format("{:^16}", text); }

		static std::string TimeRow(const std::string& label, int minutes)
		{
			const int hour = (minutes / 60) % 24;
			const int hour12 = (0 == (hour % 12)) ? 12 : (hour % 12);
			return std::format("{}{:>7}:{:02} {}", label, hour12, minutes % 60, (hour < 12) ? "AM" : "PM");
		}

		// The panel ends a short text with a NUL and sends the bytes of its memory after it, as in the
		// recordings: "  No Programs", 00 00 65. The line goes through the decoder, as on the bus.
		void Text(uint8_t line, const std::string& text, const std::vector<uint8_t>& stale = {})
		{
			std::vector<uint8_t> frame{ 0x10, 0x02, 0x41, 0x04, line };
			frame.insert(frame.end(), text.begin(), text.end());
			frame.insert(frame.end(), stale.begin(), stale.end());
			if (text.empty() && stale.empty()) { frame.push_back(0x00); }
			frame.insert(frame.end(), { 0x00, 0x10, 0x03 });   // the decoder skips the checksum and the end mark

			Messages::JandyMessage_MessageLong message;
			message.DeserializeContents(std::span<const uint8_t>(frame));
			message.Signal_MessageWasReceived();
		}

		void Highlight(uint8_t line)
		{
			if (0xFF != line) { m_Cursor = line; }
			Messages::PDAMessage_Highlight message(line);
			message.Signal_MessageWasReceived();
		}

		void Clear()
		{
			Messages::PDAMessage_Clear message;
			message.Signal_MessageWasReceived();
		}

		void Shift(int8_t lines)
		{
			const std::vector<uint8_t> frame{ 0x10, 0x02, 0x00, 0x0f, FIRST_ROW, LAST_ROW, static_cast<uint8_t>(lines), 0x00, 0x10, 0x03 };
			Messages::PDAMessage_ShiftLines message;
			message.DeserializeContents(frame);
			message.Signal_MessageWasReceived();
		}

		ShortListEnds m_ShortListEnds;
		std::size_t m_Top{ 0 };        // entry shown on the first list row
		uint8_t m_Cursor{ 9 };
		uint8_t m_ListCursor{ FIRST_ROW };
		bool m_Adding{ false };
		int m_Field{ 0 };
		std::array<int, 5> m_ClockDraft{};
		std::size_t m_ClockField{ 0 };
		Program m_Draft;
		Keys m_Key{ Keys::NoKeyCommand };
		boost::signals2::scoped_connection m_Connection;
	};

}
// namespace AqualinkAutomate::Test
