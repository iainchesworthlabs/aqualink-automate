#include <algorithm>
#include <array>
#include <ctime>
#include <source_location>
#include <utility>

#include "devices/panel_clock_correction.h"
#include "platform/safe_ctime.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::Devices
{

	PanelClockCorrection::Decision PanelClockCorrection::Evaluate(const Inputs& inputs)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("PanelClockCorrection::Evaluate", std::source_location::current());

		using enum Decision;

		if (!inputs.reading.has_value() || ((inputs.now - inputs.reading->ReadAt) > MAX_READING_AGE))
		{
			m_WrongSince.reset();
			return NoReading;
		}

		if (std::chrono::abs(inputs.reading->Difference()) < TOLERANCE)
		{
			m_WrongSince.reset();
			m_Attempts = 0;
			return Correct;
		}

		if (!m_WrongSince.has_value())
		{
			m_WrongSince = inputs.now;
		}
		if ((inputs.now - m_WrongSince.value()) < CONFIRMATION)
		{
			return Confirming;
		}

		if (m_Attempts >= MAX_ATTEMPTS)
		{
			return GivenUp;
		}
		if (m_LastAttempt.has_value() && ((inputs.now - m_LastAttempt.value()) < RETRY_INTERVAL))
		{
			return RecentAttempt;
		}
		if (!inputs.clock_synchronised.value_or(false))
		{
			return ClockNotSynchronised;
		}
		if (!inputs.time_zone_known)
		{
			return NoTimeZone;
		}
		if ((nullptr == inputs.programs) || (Scheduling::ControllerScheduleStatus::Available != inputs.programs->Status()) || (0 != inputs.programs->Unread()))
		{
			return ProgramsUnknown;
		}

		const auto local_time = Kernel::ToLocalMinute(inputs.now);
		if (!local_time.has_value())
		{
			return NoTimeZone;
		}
		if (IsProgramBetween(*inputs.programs, local_time.value(), local_time.value() + inputs.reading->Difference()))
		{
			return ProgramNearby;
		}
		if ((local_time.value() - std::chrono::floor<std::chrono::hours>(local_time.value())) >= (std::chrono::hours{ 1 } - END_OF_HOUR))
		{
			return EndOfHour;
		}

		return SetClock;
	}

	void PanelClockCorrection::NoteAttempt(std::chrono::system_clock::time_point now)
	{
		m_LastAttempt = now;
		++m_Attempts;
	}

	std::string_view PanelClockCorrection::Describe(Decision decision)
	{
		using enum Decision;

		switch (decision)
		{
		case NoReading:            return "the panel gave no time recently";
		case Correct:              return "the clock of the panel is correct";
		case Confirming:           return "the clock of the panel is wrong; the app makes sure that this continues";
		case ClockNotSynchronised: return "nothing shows that a time service keeps the clock of this computer correct";
		case NoTimeZone:           return "the app operates in UTC; set the time zone (TZ)";
		case ProgramsUnknown:      return "the app has not read all the programs of the panel";
		case ProgramNearby:        return "a program of the panel starts or stops between the two times";
		case EndOfHour:            return "the hour changes soon";
		case RecentAttempt:        return "the app tried to set it less than an hour ago";
		case GivenUp:              return "the app could not set it; it tries again after a restart";
		case SetClock:             return "the app sets the clock now";
		}
		return {};
	}

	bool PanelClockCorrection::IsProgramBetween(const Scheduling::ControllerScheduleStore& programs, std::chrono::local_time<std::chrono::minutes> a, std::chrono::local_time<std::chrono::minutes> b)
	{
		static constexpr std::chrono::minutes ONE_DAY{ std::chrono::days{ 1 } };

		// With a wrong date, no moment is without a program in between. Then compare the times of the day.
		if (std::chrono::abs(a - b) >= ONE_DAY)
		{
			b = std::chrono::floor<std::chrono::days>(a) + (b - std::chrono::floor<std::chrono::days>(b));
		}

		const auto from = std::min(a, b) - PROGRAM_MARGIN;
		const auto length = (std::max(a, b) + PROGRAM_MARGIN) - from;
		const auto first = from - std::chrono::floor<std::chrono::days>(from);
		const auto is_inside = [&first, &length](int hour, int minute)
		{
			const auto time = std::chrono::hours{ hour } + std::chrono::minutes{ minute };
			return ((time - first + ONE_DAY) % ONE_DAY) <= length;
		};

		return std::ranges::any_of(programs.List(), [&is_inside](const Scheduling::ControllerSchedule& program)
			{
				return is_inside(program.on_hour, program.on_minute) || is_inside(program.off_hour, program.off_minute);
			});
	}

	bool PanelClockCorrection::IsTimeZoneKnown(std::string_view name, std::string_view offset)
	{
		return ("+0000" != offset) || ("GMT" == name) || ("WET" == name);
	}

	bool PanelClockCorrection::IsLocalTimeZoneKnown(std::chrono::system_clock::time_point now)
	{
		std::tm local{};
		if (!Platform::SafeLocalTime(local, std::chrono::system_clock::to_time_t(now)))
		{
			return false;
		}

		constexpr std::size_t TEXT_LENGTH{ 64 };
		std::array<char, TEXT_LENGTH> name{};
		std::array<char, TEXT_LENGTH> offset{};
		const auto name_length = std::strftime(name.data(), name.size(), "%Z", &local);
		const auto offset_length = std::strftime(offset.data(), offset.size(), "%z", &local);
		return IsTimeZoneKnown({ name.data(), name_length }, { offset.data(), offset_length });
	}

}
// namespace AqualinkAutomate::Devices
