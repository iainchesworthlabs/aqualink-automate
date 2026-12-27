#pragma once

#include <chrono>
#include <map>
#include <optional>

#include <boost/uuid/uuid.hpp>

namespace AqualinkAutomate::Kernel
{

	// Recognises the filter pump runs in which the panel measures the water temperature.
	//
	// The panel sends no message that names such a run, so this uses the time at which the pump starts.
	// A start at another time, or one that the app commanded, is not a check: a pump that starts for an
	// unknown reason must not look normal. The times are from an RS-8 Combo REV T, 25 to 27 December 2026.
	class TemperatureCheckDetector
	{
	public:
		using TimePoint = std::chrono::steady_clock::time_point;

		// The recorded checks took 2 min 56 s to 3 min 27 s. If the pump stays on for longer, it has
		// another reason to run (for example, the panel now heats).
		static constexpr std::chrono::seconds MAXIMUM_DURATION{ std::chrono::minutes{ 4 } };

		// The next check starts one hour after the pump stopped (recorded: 59 min 45 s to 60 min 7 s).
		static constexpr std::chrono::seconds INTERVAL{ std::chrono::hours{ 1 } };
		static constexpr std::chrono::seconds INTERVAL_TOLERANCE{ std::chrono::minutes{ 1 } };

		// A check also starts soon after a heater is enabled, or after Service or Timeout mode ends
		// (recorded: 59 s and 70 s).
		static constexpr std::chrono::seconds START_DELAY_LIMIT{ std::chrono::minutes{ 2 } };

		// The first check of the day starts at 9:00 on the clock of the panel.
		static constexpr std::chrono::minutes FIRST_OF_DAY{ std::chrono::hours{ 9 } };
		static constexpr std::chrono::minutes FIRST_OF_DAY_TOLERANCE{ 1 };

		// The app sees the pump start some seconds after its command.
		static constexpr std::chrono::seconds COMMAND_LIMIT{ std::chrono::minutes{ 1 } };

		struct PanelState
		{
			std::optional<bool> IsPumpOn;                        // nullopt: not known at this moment
			std::map<boost::uuids::uuid, bool> EnabledHeaters;   // only the heaters with a known state
			bool IsSpaMode{ false };
			bool IsNormalMode{ true };                           // false in Service and Timeout mode
			std::optional<std::chrono::minutes> TimeOfDay;       // on the clock of the panel
		};

		// Call it at a regular interval.
		void Update(const PanelState& state, TimePoint now);

		// The app sent a command that starts the pump, so the next start is not a check.
		void NotePumpCommand(TimePoint now);

		bool IsInProgress(TimePoint now) const;

	private:
		bool IsStartOfCheck(const PanelState& state, TimePoint now) const;

		std::optional<bool> m_IsPumpOn;
		std::optional<bool> m_IsNormalMode;
		std::map<boost::uuids::uuid, bool> m_EnabledHeaters;

		std::optional<TimePoint> m_PumpStoppedAt;
		std::optional<TimePoint> m_PumpCommandedAt;
		std::optional<TimePoint> m_HeaterEnabledAt;
		std::optional<TimePoint> m_NormalModeSince;
		std::optional<TimePoint> m_CheckStartedAt;
	};

}
// namespace AqualinkAutomate::Kernel
