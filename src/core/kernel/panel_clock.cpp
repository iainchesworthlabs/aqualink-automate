#include <ctime>

#include "kernel/panel_clock.h"
#include "platform/safe_ctime.h"

namespace AqualinkAutomate::Kernel
{

	std::optional<std::chrono::local_time<std::chrono::minutes>> ToLocalMinute(std::chrono::system_clock::time_point time)
	{
		std::tm local{};
		if (!Platform::SafeLocalTime(local, std::chrono::system_clock::to_time_t(time)))
		{
			return std::nullopt;
		}

		constexpr int TM_YEAR_BASE{ 1900 };
		const std::chrono::year_month_day date{ std::chrono::year{ TM_YEAR_BASE + local.tm_year }, std::chrono::month{ static_cast<unsigned>(local.tm_mon + 1) }, std::chrono::day{ static_cast<unsigned>(local.tm_mday) } };
		return std::chrono::local_days{ date } + std::chrono::hours{ local.tm_hour } + std::chrono::minutes{ local.tm_min };
	}

}
// namespace AqualinkAutomate::Kernel
