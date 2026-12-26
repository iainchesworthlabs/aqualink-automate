#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "simulator/simulated_pool.h"

namespace AqualinkAutomate::Simulator
{

	/// A command of the simulated controller and the bytes that follow it.
	struct Frame
	{
		std::uint8_t Command{ 0x00 };
		std::vector<std::uint8_t> Data;
	};

	/// The controller's side of a OneTouch: it draws the menu screens for a keypad and acts on
	/// its keys.
	///
	/// The screens and their text follow recordings of an RS-8 Combo, REV T.0.1.  Rows that
	/// change are sent again one by one, where a real panel also uses its scroll command.
	class SimulatedOneTouch
	{
	public:
		using Clock = std::chrono::steady_clock;

		static constexpr std::size_t SCREEN_ROWS{ 12 };
		static constexpr std::size_t SCREEN_COLUMNS{ 16 };

		explicit SimulatedOneTouch(SimulatedPool& pool);

		/// Start again at the splash screen, as after a power cycle.
		void Restart(Clock::time_point now);

		/// The next part of the screen to send, or nothing if the keypad shows all of it.
		std::optional<Frame> NextFrame(Clock::time_point now);

		/// Act on a key.  The value is one of Devices::OneTouchDevice::KeyCommands.
		void OnKey(std::uint8_t key, Clock::time_point now);

		/// Whether somebody uses the menus now.
		bool IsInUse(Clock::time_point now) const;

	private:
		enum class Page
		{
			Splash,
			System,
			EquipmentStatus,
			OneTouchList,
			EquipmentList,
			Menu,
			Help,
			KeyHelp,
			ServiceHelp,
			About,
			Sensors,
			Remotes,
			Errors,
			LinkStatus,
			LinkSignal,
			ProgramList,
			ProgramDetail,
			ProgramEditor,
			SetTemperature,
			SetTime,
			SetAquaPure,
			DisplayLight,
			Lockouts,
			Password,
			ProgramGroup,
			SystemSetup,
			LabelAuxList,
			LabelAux,
			SpaSwitchCount,
			SpaSwitchButtons,
			SpaSwitchPicker,
			SpaLinkCount,
			SpaLinkButtons,
			SpaLinkPicker,
			Boost
		};

		struct Screen
		{
			std::array<std::string, SCREEN_ROWS> Rows;
			std::uint8_t Cursor{ 0xFF };

			bool operator==(const Screen&) const = default;
		};

		// A page whose text does not change, with the pages that Select opens.
		struct FixedPage
		{
			std::array<std::string, SCREEN_ROWS> Rows;
			std::uint8_t FirstRow{ 0 };
			std::uint8_t LastRow{ 0 };
			std::map<std::uint8_t, Page> Opens;
			Page Back{ Page::System };
		};

		static const std::map<Page, FixedPage>& FixedPages();

		void Open(Page page, std::uint8_t cursor);
		void Return(Page page);
		void QueueChanges();
		void ShowIdlePages(Clock::time_point now);

		Screen Draw() const;
		void DrawSystem(Screen& screen) const;
		void DrawEquipmentStatus(Screen& screen) const;
		void DrawEquipmentList(Screen& screen) const;
		void DrawProgramList(Screen& screen) const;
		void DrawProgramDetail(Screen& screen) const;
		void DrawProgramEditor(Screen& screen) const;
		void DrawSpaSwitchButtons(Screen& screen) const;
		void DrawBoost(Screen& screen) const;

		bool MoveCursor(std::uint8_t key, std::uint8_t first, std::uint8_t last);
		void PressOnFixedPage(const FixedPage& page, std::uint8_t key);
		void PressOnEquipmentList(std::uint8_t key);
		void PressOnOneTouchList(std::uint8_t key);
		void PressOnProgramList(std::uint8_t key);
		void PressOnProgramDetail(std::uint8_t key);
		void PressInProgramEditor(std::uint8_t key);
		void PressOnValues(std::uint8_t key);
		void PressOnLabelAuxList(std::uint8_t key);
		void PressOnSpaSwitchButtons(std::uint8_t key);
		void PressInSpaSwitchPicker(std::uint8_t key);
		void PressOnSpaLinkButtons(std::uint8_t key);
		void PressInSpaLinkPicker(std::uint8_t key);
		void PressOnBoost(std::uint8_t key);

		Equipment SelectedEquipment() const;
		std::pair<int, int> SelectedButton() const;
		std::size_t SelectedSpaLinkButton() const;

		SimulatedPool& m_Pool;

		Page m_Page{ Page::Splash };
		std::uint8_t m_Cursor{ 0xFF };
		std::map<Page, std::uint8_t> m_CursorOnPage;   // where the cursor was when another page opened
		std::size_t m_ProgramListTop{ 0 };
		std::size_t m_SpaLinkListTop{ 0 };
		std::size_t m_SpaLinkFunctionTop{ 0 };
		std::size_t m_SelectedAux{ 0 };

		bool m_IsEditing{ false };
		int m_EditedValue{ 0 };
		bool m_IsNewProgram{ false };
		int m_ProgramField{ 0 };
		Program m_EditedProgram;
		std::size_t m_PickedFunction{ 0 };

		bool m_IsNewPage{ true };
		Screen m_Sent;
		std::deque<Frame> m_Queue;
		Clock::time_point m_LastKey;
		Clock::time_point m_PageOpened;
	};

}
// namespace AqualinkAutomate::Simulator
