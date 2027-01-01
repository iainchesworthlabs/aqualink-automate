#include "link_mux.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr uint8_t MAGIC_1{ 0xA5 };
		constexpr uint8_t MAGIC_2{ 0x5A };
	}

	std::array<uint8_t, PacketReader::HEADER_SIZE> PacketHeader(Channel channel, std::size_t length)
	{
		return { MAGIC_1, MAGIC_2, static_cast<uint8_t>(channel), static_cast<uint8_t>(length & 0xFF), static_cast<uint8_t>(length >> 8) };
	}

	uint8_t PacketChecksum(Channel channel, std::span<const uint8_t> payload)
	{
		auto sum = static_cast<uint8_t>(static_cast<uint8_t>(channel) + (payload.size() & 0xFF) + (payload.size() >> 8));
		for (const auto byte : payload)
		{
			sum = static_cast<uint8_t>(sum + byte);
		}
		return sum;
	}

	bool PacketReader::Push(uint8_t byte)
	{
		switch (m_State)
		{
		case State::Magic1:
			m_State = (MAGIC_1 == byte) ? State::Magic2 : State::Magic1;
			return false;

		case State::Magic2:
			if (MAGIC_1 != byte)
			{
				m_State = (MAGIC_2 == byte) ? State::ChannelByte : State::Magic1;
			}
			return false;

		case State::ChannelByte:
			m_Channel = static_cast<Channel>(byte);
			m_State = State::LengthLow;
			return false;

		case State::LengthLow:
			m_Length = byte;
			m_State = State::LengthHigh;
			return false;

		case State::LengthHigh:
			m_Length |= static_cast<std::size_t>(byte) << 8;
			m_Received = 0;
			if (MAX_PAYLOAD < m_Length)
			{
				m_State = State::Magic1;
			}
			else
			{
				m_State = (0 == m_Length) ? State::Checksum : State::Payload;
			}
			return false;

		case State::Payload:
			m_Payload[m_Received++] = byte;
			if (m_Received == m_Length)
			{
				m_State = State::Checksum;
			}
			return false;

		case State::Checksum:
			m_State = State::Magic1;
			return (PacketChecksum(m_Channel, Payload()) == byte);
		}

		return false;
	}

}
// namespace HeaterBridge
