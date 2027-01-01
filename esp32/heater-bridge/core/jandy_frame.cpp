#include "jandy_frame.h"

#include <algorithm>

namespace HeaterBridge
{

	namespace
	{
		constexpr uint8_t DLE{ 0x10 };
		constexpr uint8_t STX{ 0x02 };
		constexpr uint8_t ETX{ 0x03 };
		constexpr uint8_t NUL{ 0x00 };

		// Destination, command and checksum.
		constexpr std::size_t MINIMUM_BODY{ 3 };

		uint8_t Checksum(std::span<const uint8_t> body)
		{
			uint32_t sum = DLE + STX;
			for (const auto byte : body)
			{
				sum += byte;
			}
			return static_cast<uint8_t>(sum & 0xFF);
		}
	}

	WireBytes EncodeFrame(uint8_t destination, std::span<const uint8_t> command_and_data)
	{
		WireBytes wire;

		const auto append = [&wire](uint8_t byte)
		{
			wire.bytes[wire.size++] = byte;
		};

		const auto append_escaped = [&append](uint8_t byte)
		{
			append(byte);
			if (DLE == byte)
			{
				append(NUL);
			}
		};

		const auto content = command_and_data.first(std::min(command_and_data.size(), JandyFrame::MAX_DATA + 1));

		append(DLE);
		append(STX);
		append_escaped(destination);

		uint32_t sum = DLE + STX + destination;
		for (const auto byte : content)
		{
			append_escaped(byte);
			sum += byte;
		}

		append_escaped(static_cast<uint8_t>(sum & 0xFF));
		append(DLE);
		append(ETX);

		return wire;
	}

	bool JandyFrameDecoder::Push(uint8_t byte)
	{
		if (!m_AfterDle)
		{
			if (DLE == byte)
			{
				m_AfterDle = true;
			}
			else if (State::Body == m_State)
			{
				Append(byte);
			}
			return false;
		}

		m_AfterDle = false;

		switch (byte)
		{
		case STX:
			if (State::Body == m_State)
			{
				++m_DamagedFrames;
			}
			Start();
			return false;

		case ETX:
			return (State::Body == m_State) && Finish();

		case NUL:
			if (State::Body == m_State)
			{
				Append(DLE);
			}
			return false;

		default:
			// A DLE that is not part of an escape: the frame is damaged. Wait for the next start.
			if (State::Body == m_State)
			{
				++m_DamagedFrames;
				m_State = State::Idle;
			}
			m_AfterDle = (DLE == byte);
			return false;
		}
	}

	void JandyFrameDecoder::Start()
	{
		m_State = State::Body;
		m_BodySize = 0;
		m_Overflow = false;
	}

	void JandyFrameDecoder::Append(uint8_t byte)
	{
		if (m_BodySize < m_Body.size())
		{
			m_Body[m_BodySize++] = byte;
		}
		else
		{
			// Other devices on the link have longer messages. They are not for a heater.
			m_Overflow = true;
		}
	}

	bool JandyFrameDecoder::Finish()
	{
		m_State = State::Idle;

		if (m_Overflow)
		{
			return false;
		}

		const std::span<const uint8_t> body{ m_Body.data(), m_BodySize };
		if ((body.size() < MINIMUM_BODY) || (Checksum(body.first(body.size() - 1)) != body.back()))
		{
			++m_DamagedFrames;
			return false;
		}

		m_Frame.destination = body[0];
		m_Frame.command = body[1];
		m_Frame.data_size = body.size() - MINIMUM_BODY;
		std::copy_n(body.begin() + 2, m_Frame.data_size, m_Frame.data.begin());
		return true;
	}

}
// namespace HeaterBridge
