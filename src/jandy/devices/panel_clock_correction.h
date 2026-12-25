#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "kernel/panel_clock.h"
#include "scheduling/controller_schedule.h"

namespace AqualinkAutomate::Devices
{

	// Decides when the app sets the clock of the panel to the local time. It only decides: SetClockGoal
	// does the work on the keypad.
	//
	// The programs of the panel start when its clock reaches their start time. If the clock moves over
	// that time, the panel can miss the start or stop, or do it two times. Thus the app waits until no
	// program starts or stops between the wrong time and the correct time.
	class PanelClockCorrection
	{
	public:
		enum class Decision : std::uint8_t
		{
			NoReading,             // no recent time from the panel
			Correct,               // the difference is small
			Confirming,            // the difference must continue for some time first
			ClockNotSynchronised,  // nothing shows that the clock of this computer is correct
			NoTimeZone,            // the app operates in UTC, so the local time is probably not known
			ProgramsUnknown,       // the app has not read all the programs of the panel
			ProgramNearby,         // a program starts or stops between the two times
			EndOfHour,             // the hour can change while the app sets the clock
			RecentAttempt,         // wait before the next try
			GivenUp,               // it failed too many times
			SetClock
		};

		struct Inputs
		{
			std::chrono::system_clock::time_point now;
			std::optional<Kernel::PanelClockReading> reading;
			std::optional<bool> clock_synchronised;
			bool time_zone_known{ false };
			const Scheduling::ControllerScheduleStore* programs{ nullptr };
		};

		// Differences below this stay: the panel sends whole minutes, so a smaller one is not certain.
		static constexpr std::chrono::minutes TOLERANCE{ 3 };
		static constexpr std::chrono::minutes MAX_READING_AGE{ 5 };
		static constexpr std::chrono::minutes CONFIRMATION{ 10 };
		static constexpr std::chrono::minutes PROGRAM_MARGIN{ 5 };
		static constexpr std::chrono::minutes END_OF_HOUR{ 5 };
		static constexpr std::chrono::hours RETRY_INTERVAL{ 1 };
		static constexpr std::uint32_t MAX_ATTEMPTS{ 3 };

		Decision Evaluate(const Inputs& inputs);

		// Call this when the app starts to set the clock.
		void NoteAttempt(std::chrono::system_clock::time_point now);

		static std::string_view Describe(Decision decision);

		// Does a program start or stop between the two times, or near one of them? Looks at the time of
		// the day only, not at the days of the week, so it can wait longer than necessary.
		static bool IsProgramBetween(const Scheduling::ControllerScheduleStore& programs, std::chrono::local_time<std::chrono::minutes> a, std::chrono::local_time<std::chrono::minutes> b);

		// A place that uses UTC as its local time has a different name for it (GMT, for example). The
		// name "UTC", or an unknown name with no offset, shows that nobody set the time zone.
		static bool IsTimeZoneKnown(std::string_view name, std::string_view offset);
		static bool IsLocalTimeZoneKnown(std::chrono::system_clock::time_point now);

	private:
		std::optional<std::chrono::system_clock::time_point> m_WrongSince;
		std::optional<std::chrono::system_clock::time_point> m_LastAttempt;
		std::uint32_t m_Attempts{ 0 };
	};

}
// namespace AqualinkAutomate::Devices
