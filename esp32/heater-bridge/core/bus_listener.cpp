#include "bus_listener.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr uint8_t MASTER_ADDRESS{ 0x00 };
	}

	std::optional<WireBytes> BusListener::OnByte(uint8_t byte, const HeaterReport& report, bool may_answer, uint64_t now_ms)
	{
		if (!m_Decoder.Push(byte))
		{
			return std::nullopt;
		}

		const auto& frame = m_Decoder.Frame();
		++m_Health.good_frames;

		// A reply does not name its sender. It belongs to the message just before it.
		if ((MASTER_ADDRESS == frame.destination) && m_PollIsOpen)
		{
			++m_Health.other_answers;
		}
		m_PollIsOpen = false;

		auto reply = m_Device.OnFrame(frame, report, now_ms);
		if (!reply)
		{
			return std::nullopt;
		}

		++m_Health.heater_polls;

		if (!may_answer)
		{
			m_PollIsOpen = true;
			return std::nullopt;
		}

		return reply;
	}

	LinkHealth BusListener::Health() const
	{
		auto health = m_Health;
		health.damaged_frames = m_Decoder.DamagedFrames() - m_DamagedBefore;
		return health;
	}

	void BusListener::ResetHealth()
	{
		m_Health = {};
		m_DamagedBefore = m_Decoder.DamagedFrames();
	}

}
// namespace HeaterBridge
