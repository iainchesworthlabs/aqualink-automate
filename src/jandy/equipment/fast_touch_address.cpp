#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

#include "equipment/fast_touch_address.h"

namespace AqualinkAutomate::Equipment
{

	void FastTouchAddress::OnMessage(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id)
	{
		using enum Messages::JandyMessageIds;

		// An ACK does not name its sender: it belongs to the message immediately before it.
		if (const auto probed = std::exchange(m_Probed, std::nullopt); probed.has_value())
		{
			auto& count = m_Unanswered[probed.value()];
			if (Ack == id)
			{
				count = IN_USE;
			}
			else if (count < PROBES_WITH_NO_ANSWER)
			{
				++count;
			}
		}

		const std::uint8_t address = destination.Id()();
		if (std::ranges::contains(CANDIDATES, address))
		{
			if (Probe == id)
			{
				m_Probed = address;
			}
			else
			{
				m_Unanswered[address] = IN_USE;
			}
		}
	}

	bool FastTouchAddress::IsFree(std::uint8_t address) const
	{
		const auto count = m_Unanswered.find(address);
		return (m_Unanswered.end() != count) && (PROBES_WITH_NO_ANSWER == count->second);
	}

}
// namespace AqualinkAutomate::Equipment
