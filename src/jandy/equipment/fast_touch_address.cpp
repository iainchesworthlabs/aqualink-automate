#include <algorithm>
#include <cstdint>
#include <optional>
#include <source_location>
#include <utility>

#include "equipment/fast_touch_address.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::Equipment
{

	void FastTouchAddress::OnMessage(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("FastTouchAddress::OnMessage", std::source_location::current());

		using enum Messages::JandyMessageIds;

		const std::uint8_t address = destination.Id()();

		// An ACK does not name its sender: it belongs to the message immediately before it. Any other
		// message to the controller is also an answer.
		if (const auto asked = std::exchange(m_AwaitingAnswerFrom, std::nullopt); asked.has_value())
		{
			if ((Ack == id) || (Devices::DeviceClasses::AqualinkMaster == destination.Class()))
			{
				m_Answered.insert(asked.value());
			}
			else if (m_IsAwaitingAnswerToProbe)
			{
				auto& count = m_UnansweredProbes[asked.value()];
				count = std::min<std::uint8_t>(count + 1, PROBES_WITH_NO_ANSWER);
			}
		}

		const bool is_candidate = std::ranges::contains(CANDIDATES, address);
		if (!is_candidate && !std::ranges::contains(CANDIDATES, address, DirectHalf))
		{
			return;
		}

		m_AwaitingAnswerFrom = address;
		m_IsAwaitingAnswerToProbe = is_candidate && (Probe == id);
		if (is_candidate && (Probe != id))
		{
			// The controller has a session with this address, so count the probes again.
			m_UnansweredProbes.erase(address);
		}
	}

	bool FastTouchAddress::IsFree(std::uint8_t address) const
	{
		const auto count = m_UnansweredProbes.find(address);
		return (m_UnansweredProbes.end() != count)
			&& (PROBES_WITH_NO_ANSWER == count->second)
			&& IsSilent(address)
			&& IsSilent(DirectHalf(address));
	}

	bool FastTouchAddress::IsSilent(std::uint8_t address) const
	{
		return (std::ranges::contains(CANDIDATES, address) || std::ranges::contains(CANDIDATES, address, DirectHalf))
			&& !m_Answered.contains(address);
	}

}
// namespace AqualinkAutomate::Equipment
