#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <source_location>
#include <span>
#include <utility>

#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "profiling/profiling.h"
#include "serial/rfc2217/rfc2217_protocol_handler.h"

using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Profiling;

namespace AqualinkAutomate::Serial::RFC2217
{

	std::optional<uint8_t> ProtocolHandler::ProcessIAC(uint8_t byte)
	{
		m_State = State::DATA;

		switch (byte)
		{
		case Constants::IAC:
			return byte;  // Escaped IAC

		case Constants::SB:
			m_CommandBuffer.clear();
			m_State = State::SUBNEG;
			return std::nullopt;

		case Constants::WILL:
		case Constants::WONT:
		case Constants::DO:
		case Constants::DONT:
			m_Verb = byte;
			m_State = State::COMMAND;
			return std::nullopt;

		default:
			break;
		}

		// The two-byte Telnet commands (0xF0 to 0xF9) need nothing from us. An adapter can send NOP
		// to keep the connection open.  "Are you there" gets no text as an answer, because the
		// adapter would put it on the RS-485 bus.
		if (byte < Constants::SE)
		{
			LogDebug(Channel::Serial, [byte] { return std::format("Unknown RFC2217 command byte: 0x{:02X}", byte); });
		}
		return std::nullopt;
	}

	std::optional<uint8_t> ProtocolHandler::ProcessCommand(uint8_t byte)
	{
		m_State = State::DATA;
		HandleOption(m_Verb, byte);
		return std::nullopt;
	}

	void ProtocolHandler::AppendToCommand(uint8_t byte)
	{
		// Security: Check buffer size before appending
		if (m_CommandBuffer.size() >= MAX_COMMAND_BUFFER_SIZE)
		{
			LogWarning(Channel::Serial, "The network adapter sent an RFC2217 command without an end; the app ignores it");
			m_CommandBuffer.clear();
			m_State = State::DATA;
			return;
		}
		m_CommandBuffer.push_back(byte);
	}

	void ProtocolHandler::FinishSubneg()
	{
		m_State = State::DATA;
		if ((m_CommandBuffer.size() >= 2) && (Constants::COM_PORT_OPTION == m_CommandBuffer[0]))
		{
			HandleCommand(m_CommandBuffer[1], std::span{ m_CommandBuffer }.subspan(2));
		}
	}

	void ProtocolHandler::ProcessSubneg(uint8_t byte)
	{
		if (Constants::IAC == byte)
		{
			m_State = State::SUBNEG_IAC;
			return;
		}

		// A state of 0xFF that the adapter did not send as two bytes hides the end of the
		// notification: FF FF F0 is then the state and the end. A state has only one byte, so SE
		// here cannot be data. Without this rule, serial data is lost until the buffer is full.
		const bool is_state = (3 == m_CommandBuffer.size())
			&& (Constants::COM_PORT_OPTION == m_CommandBuffer[0])
			&& (((Constants::NOTIFY_LINESTATE + Constants::SERVER_OFFSET) == m_CommandBuffer[1]) || ((Constants::NOTIFY_MODEMSTATE + Constants::SERVER_OFFSET) == m_CommandBuffer[1]));
		if (is_state && (Constants::IAC == m_CommandBuffer[2]) && (Constants::SE == byte))
		{
			FinishSubneg();
			return;
		}

		AppendToCommand(byte);
	}

	void ProtocolHandler::ProcessSubnegIAC(uint8_t byte)
	{
		if (Constants::SE == byte)
		{
			FinishSubneg();
			return;
		}

		if (Constants::IAC != byte)
		{
			LogDebug(Channel::Serial, [byte] { return std::format("Unexpected byte in RFC2217 command: 0x{:02X}", byte); });
		}
		m_State = State::SUBNEG;
		AppendToCommand(byte);
	}

	std::size_t ProtocolHandler::FilterInboundData(std::span<uint8_t> raw, Clock::time_point now)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ProtocolHandler::FilterInboundData", std::source_location::current());

		// Compact decoded data bytes to the front of the same buffer.  out_pos is
		// always <= the index of the byte currently being read, so the in-place
		// rewrite can never overrun its own source.
		std::size_t out_pos = 0;

		for (const uint8_t byte : raw)
		{
			if (const auto data_byte = ProcessByte(byte); data_byte.has_value())
			{
				raw[out_pos++] = *data_byte;
			}
		}

		// If the adapter sends serial data but no answer, it does not know RFC2217. When there is no
		// data either, the reconnector reports the silence.
		if ((OptionState::Requested == m_ComPort) && !m_IsNoAnswerReported && (0 < out_pos) && ((now - m_InitializedAt) >= ANSWER_TIMEOUT))
		{
			m_IsNoAnswerReported = true;
			LogWarning(Channel::Serial, "The network adapter sends data, but does not answer about RFC2217. It is probably set to raw TCP, which damages messages that contain the byte 0xFF. Set the adapter to use RFC2217 (Telnet), or set the app to raw TCP (--rawtcp)");
		}

		return out_pos;
	}

	std::optional<uint8_t> ProtocolHandler::ProcessByte(uint8_t byte)
	{
		switch (m_State)
		{
		case State::DATA:
			if (byte == Constants::IAC) [[unlikely]]
			{
				m_State = State::IAC;
				return std::nullopt;
			}
			return byte;

		case State::IAC:
			return ProcessIAC(byte);

		case State::COMMAND:
			return ProcessCommand(byte);

		case State::SUBNEG:
			ProcessSubneg(byte);
			return std::nullopt;

		case State::SUBNEG_IAC:
			ProcessSubnegIAC(byte);
			return std::nullopt;
		}

		std::unreachable();
	}

}
// namespace AqualinkAutomate::Serial::RFC2217
