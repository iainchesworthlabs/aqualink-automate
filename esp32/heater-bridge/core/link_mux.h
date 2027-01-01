#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace HeaterBridge
{

	// One USB cable carries several streams between the board and the bench tool on the PC.
	enum class Channel : uint8_t
	{
		Bus = 0,		// Raw bytes of the RS-485 link, in both directions.
		State = 1,		// The same JSON as /api/state.
		Command = 2,	// The same text as /api/command. The answer has the same channel.
		Trace = 3,		// A part of /api/trace. An empty part is the end.
		TraceRequest = 4,
		History = 5,		// An empty packet asks for it. The answer is the same JSON as /api/history.
	};

	// A packet is: A5 5A, channel, length (2 bytes, low byte first), payload, checksum.
	// Text that the boot loader prints on the same cable is skipped.
	class PacketReader
	{
	public:
		static constexpr std::size_t MAX_PAYLOAD{ 256 };
		static constexpr std::size_t HEADER_SIZE{ 5 };

		bool Push(uint8_t byte);

		Channel PacketChannel() const { return m_Channel; }
		std::span<const uint8_t> Payload() const { return { m_Payload.data(), m_Length }; }

	private:
		enum class State : uint8_t
		{
			Magic1,
			Magic2,
			ChannelByte,
			LengthLow,
			LengthHigh,
			Payload,
			Checksum,
		};

		State m_State{ State::Magic1 };
		Channel m_Channel{ Channel::Bus };
		std::size_t m_Length{ 0 };
		std::size_t m_Received{ 0 };
		uint8_t m_Sum{ 0 };
		std::array<uint8_t, MAX_PAYLOAD> m_Payload{};
	};

	std::array<uint8_t, PacketReader::HEADER_SIZE> PacketHeader(Channel channel, std::size_t length);
	uint8_t PacketChecksum(Channel channel, std::span<const uint8_t> payload);

}
// namespace HeaterBridge
