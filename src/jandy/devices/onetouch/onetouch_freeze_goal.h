#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "devices/onetouch/onetouch_keypad.h"
#include "kernel/data_hub.h"

namespace AqualinkAutomate::Devices::OneTouch
{

	// Changes the freeze protection set point: Menu, System Setup, Freeze Protect. The page opens with
	// the temperature selected, and the arrow keys change it by one degree. Select saves it and opens a
	// list of equipment. There, Select would change which equipment has the freeze protection, so the
	// goal presses only Back. The panel then shows the temperature again, which proves the change. Back
	// on the page with the temperature leaves it without a change.
	//
	// The pages come from the training emulator of the manufacturer (RS-8 Combo, T.0.1).
	class FreezeProtectionGoal : public IKeypadGoal
	{
	public:
		// `data_hub` receives its present value again if the panel does not save the new one, because the
		// app also reads the page during the change.
		FreezeProtectionGoal(std::shared_ptr<Kernel::DataHub> data_hub, uint8_t degrees);
		~FreezeProtectionGoal() override;

		FreezeProtectionGoal(const FreezeProtectionGoal&) = delete;
		FreezeProtectionGoal& operator=(const FreezeProtectionGoal&) = delete;

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return m_Desc; }

	private:
		enum class Phase
		{
			ToSystemSetup,
			OpenPage,
			Editing,
			Saved,       // Select is sent; wait for the list of equipment
			Verifying    // Back is sent; the panel shows the saved temperature
		};

		static constexpr uint32_t STEP_LIMIT{ 500 };
		static constexpr uint32_t SCROLL_LIMIT{ 40 };
		static constexpr uint32_t WAIT_LIMIT{ 40 };         // polls for a page or a value
		static constexpr uint32_t SETTLED_AFTER_CHANGE{ 2 };   // polls without a change, when the key had an effect
		static constexpr uint32_t SETTLED_NO_CHANGE{ 5 };      // polls without a change, when it had none
		static constexpr uint32_t KEY_LIMIT{ 20 };

		// Did the panel finish what the last key started? A late panel shows it some polls later, and a
		// key for an old screen could open another page or save another value.
		bool IsSettled(const KeypadContext& ctx);
		void Press(KeypadContext& ctx, Navigation::NavKeyCommand key);

		GoalStatus Navigate(KeypadContext& ctx);
		GoalStatus OpenPage(KeypadContext& ctx);
		GoalStatus Edit(KeypadContext& ctx);
		GoalStatus LeaveList(KeypadContext& ctx);
		GoalStatus Verify(KeypadContext& ctx);
		GoalStatus WaitOrFail(KeypadContext& ctx, std::string_view reason);
		GoalStatus Fail(KeypadContext& ctx, std::string_view reason) const;

		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::optional<Kernel::Temperature> m_ValueBefore;
		int m_Target;
		std::string m_Desc;
		Phase m_Phase{ Phase::ToSystemSetup };
		bool m_Started{ false };
		bool m_HasChangedValue{ false };      // an arrow key is sent, and the change is not proved
		std::string m_LastScreen;
		uint32_t m_QuietPolls{ 0 };
		bool m_ChangedSinceKey{ false };
		uint32_t m_StepCount{ 0 };
		uint32_t m_WaitCount{ 0 };
		uint32_t m_KeyCount{ 0 };
	};

}
// namespace AqualinkAutomate::Devices::OneTouch
