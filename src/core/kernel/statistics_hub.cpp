#include "kernel/statistics_hub.h"

namespace AqualinkAutomate::Kernel
{

	StatisticsHub::StatisticsHub() = default;

	std::uint64_t StatisticsHub::TotalMessageCount() const
	{
		std::uint64_t total = 0;
		for (const auto& entry : MessageCounts)
		{
			total += entry.second.Count();
		}
		return total;
	}

}
// namespace AqualinkAutomate::Kernel
