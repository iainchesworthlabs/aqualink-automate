#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "logging/logging.h"
#include "profiling/profiling.h"
#include "serial/serial_port_config.h"
#include "serial/rfc2217/rfc2217_protocol_handler.h"

using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Profiling;

namespace AqualinkAutomate::Serial::RFC2217
{

	namespace
	{
		constexpr std::array SETTINGS{ Constants::SET_BAUDRATE, Constants::SET_DATASIZE, Constants::SET_PARITY, Constants::SET_STOPSIZE, Constants::SET_CONTROL };

		constexpr uint8_t EncodeParity(Serial::Parity parity)
		{
			using enum Serial::Parity;
			switch (parity)
			{
			case None:  return 1;
			case Odd:   return 2;
			case Even:  return 3;
			}
			std::unreachable();
		}

		// The values are not in order of length: 1.5 stop bits came last.
		constexpr uint8_t EncodeStopBits(Serial::StopBits stop_bits)
		{
			using enum Serial::StopBits;
			switch (stop_bits)
			{
			case One:           return 1;
			case Two:           return 2;
			case OnePointFive:  return 3;
			}
			std::unreachable();
		}

		// 0 asks for the current setting and changes nothing.
		constexpr uint8_t EncodeFlowControl(Serial::FlowControl flow_control)
		{
			using enum Serial::FlowControl;
			switch (flow_control)
			{
			case None:      return 1;
			case Software:  return 2;
			case Hardware:  return 3;
			}
			std::unreachable();
		}

		constexpr std::string_view SettingName(uint8_t command)
		{
			switch (command)
			{
			case Constants::SET_BAUDRATE:  return "baud rate";
			case Constants::SET_DATASIZE:  return "number of data bits";
			case Constants::SET_PARITY:    return "parity";
			case Constants::SET_STOPSIZE:  return "number of stop bits";
			case Constants::SET_CONTROL:   return "flow control";
			default:                       return "setting";
			}
		}

		// The values that RFC 2217 gives, in words.
		std::string DescribeValue(uint8_t command, std::span<const uint8_t> value)
		{
			uint32_t number = 0;
			for (const uint8_t byte : value)
			{
				number = (number << 8) | byte;
			}

			constexpr std::array<std::string_view, 6> PARITIES{ "", "none", "odd", "even", "mark", "space" };
			constexpr std::array<std::string_view, 4> STOP_BITS{ "", "1", "2", "1.5" };
			constexpr std::array<std::string_view, 4> FLOW_CONTROLS{ "", "none", "XON/XOFF", "hardware" };

			const auto name = [number](auto names) { return ((0 < number) && (number < names.size())) ? std::string{ names[number] } : std::to_string(number); };
			switch (command)
			{
			case Constants::SET_PARITY:    return name(PARITIES);
			case Constants::SET_STOPSIZE:  return name(STOP_BITS);
			case Constants::SET_CONTROL:   return name(FLOW_CONTROLS);
			default:                       return std::to_string(number);
			}
		}
	}
	// unnamed namespace

	void ProtocolHandler::Initialize()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("RFC2217_ProtocolHandler::Initialize", std::source_location::current());

		LogDebug(Channel::Serial, "Asking the adapter to use RFC2217");

		m_State = State::DATA;
		m_CommandBuffer.clear();
		m_PendingControl.clear();
		m_LocalBinary = m_RemoteBinary = OptionState::No;
		m_LocalSuppressGoAhead = m_RemoteSuppressGoAhead = OptionState::No;
		m_IsSuspended = false;
		m_IsNoAnswerReported = false;
		m_InitializedAt = Clock::now();

		// Only this until the adapter agrees: an adapter that is set to raw TCP puts each byte on
		// the RS-485 bus.
		m_ComPort = OptionState::Requested;
		SendOption(Constants::WILL, Constants::COM_PORT_OPTION);
	}

	void ProtocolHandler::Shutdown()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("RFC2217_ProtocolHandler::Shutdown", std::source_location::current());

		m_CommandBuffer.clear();
		m_PendingControl.clear();
		m_ComPort = OptionState::No;
	}

	void ProtocolHandler::set_baud_rate(uint32_t baud_rate)
	{
		m_Config.baud_rate = baud_rate;
		SendSetting(Constants::SET_BAUDRATE);
	}

	void ProtocolHandler::set_character_size(uint8_t size)
	{
		m_Config.character_size = size;
		SendSetting(Constants::SET_DATASIZE);
	}

	void ProtocolHandler::set_parity(Serial::Parity parity)
	{
		m_Config.parity = parity;
		SendSetting(Constants::SET_PARITY);
	}

	void ProtocolHandler::set_stop_bits(Serial::StopBits stop_bits)
	{
		m_Config.stop_bits = stop_bits;
		SendSetting(Constants::SET_STOPSIZE);
	}

	void ProtocolHandler::set_flow_control(Serial::FlowControl flow_control)
	{
		m_Config.flow_control = flow_control;
		SendSetting(Constants::SET_CONTROL);
	}

	void ProtocolHandler::ControlSent(std::size_t bytes)
	{
		m_PendingControl.erase(m_PendingControl.begin(), m_PendingControl.begin() + static_cast<std::ptrdiff_t>(std::min(bytes, m_PendingControl.size())));
	}

	void ProtocolHandler::QueueControl(std::span<const uint8_t> bytes)
	{
		if ((m_PendingControl.size() + bytes.size()) > MAX_PENDING_CONTROL_SIZE)
		{
			LogWarning(Channel::Serial, "The network adapter sends too many RFC2217 requests; one gets no answer");
			return;
		}
		m_PendingControl.insert(m_PendingControl.end(), bytes.begin(), bytes.end());
	}

	void ProtocolHandler::SendOption(uint8_t verb, uint8_t option)
	{
		QueueControl(std::array{ Constants::IAC, verb, option });
	}

	void ProtocolHandler::SendCommand(uint8_t command, std::span<const uint8_t> data)
	{
		std::vector<uint8_t> packet{ Constants::IAC, Constants::SB, Constants::COM_PORT_OPTION, command };
		for (const uint8_t byte : data)
		{
			packet.insert(packet.end(), (Constants::IAC == byte) ? 2 : 1, byte);
		}
		packet.push_back(Constants::IAC);
		packet.push_back(Constants::SE);
		QueueControl(packet);
	}

	void ProtocolHandler::SendSetting(uint8_t command)
	{
		if (IsAgreed())
		{
			SendCommand(command, EncodeSetting(command));
		}
	}

	void ProtocolHandler::SendAllSettings()
	{
		for (const uint8_t command : SETTINGS)
		{
			SendSetting(command);
		}
	}

	std::vector<uint8_t> ProtocolHandler::EncodeSetting(uint8_t command) const
	{
		switch (command)
		{
		case Constants::SET_BAUDRATE:
			return
			{
				static_cast<uint8_t>((m_Config.baud_rate >> 24) & 0xFF),
				static_cast<uint8_t>((m_Config.baud_rate >> 16) & 0xFF),
				static_cast<uint8_t>((m_Config.baud_rate >> 8) & 0xFF),
				static_cast<uint8_t>(m_Config.baud_rate & 0xFF)
			};
		case Constants::SET_DATASIZE:  return { m_Config.character_size };
		case Constants::SET_PARITY:    return { EncodeParity(m_Config.parity) };
		case Constants::SET_STOPSIZE:  return { EncodeStopBits(m_Config.stop_bits) };
		case Constants::SET_CONTROL:   return { EncodeFlowControl(m_Config.flow_control) };
		default:                       return {};
		}
	}

	void ProtocolHandler::HandleOption(uint8_t verb, uint8_t option)
	{
		LogTrace(Channel::Serial, [verb, option] { return std::format("RFC2217 option request received: 0x{:02X} 0x{:02X}", verb, option); });

		const bool is_yes = (Constants::DO == verb) || (Constants::WILL == verb);

		if (Constants::COM_PORT_OPTION == option)
		{
			// The adapter must say DO. Accept WILL too, because some adapters use the same word as we do.
			if (is_yes || (Constants::DONT == verb))
			{
				HandleComPortAnswer(is_yes);
			}
			return;
		}

		const bool is_about_us = (Constants::DO == verb) || (Constants::DONT == verb);
		switch (option)
		{
		case Constants::BINARY_OPTION:
			is_about_us ? HandleLocalOption(m_LocalBinary, is_yes, option) : HandleRemoteOption(m_RemoteBinary, is_yes, option);
			break;
		case Constants::SUPPRESS_GO_AHEAD_OPTION:
			is_about_us ? HandleLocalOption(m_LocalSuppressGoAhead, is_yes, option) : HandleRemoteOption(m_RemoteSuppressGoAhead, is_yes, option);
			break;
		default:
			// Refuse what we do not know. A refusal needs no answer, because the option was never on.
			if (is_yes)
			{
				SendOption(is_about_us ? Constants::WONT : Constants::DONT, option);
			}
			break;
		}
	}

	void ProtocolHandler::HandleLocalOption(OptionState& state, bool is_accepted, uint8_t option)
	{
		const auto before = std::exchange(state, is_accepted ? OptionState::Yes : OptionState::No);
		if (is_accepted && (OptionState::No == before))
		{
			SendOption(Constants::WILL, option);
		}
		else if (!is_accepted && (OptionState::Yes == before))
		{
			SendOption(Constants::WONT, option);
		}
	}

	void ProtocolHandler::HandleRemoteOption(OptionState& state, bool is_offered, uint8_t option)
	{
		const auto before = std::exchange(state, is_offered ? OptionState::Yes : OptionState::No);
		if (is_offered && (OptionState::No == before))
		{
			SendOption(Constants::DO, option);
		}
		else if (!is_offered && (OptionState::Yes == before))
		{
			SendOption(Constants::DONT, option);
		}
	}

	void ProtocolHandler::HandleComPortAnswer(bool is_accepted)
	{
		const auto before = std::exchange(m_ComPort, is_accepted ? OptionState::Yes : OptionState::No);
		if (before == m_ComPort)
		{
			return;
		}

		if (!is_accepted)
		{
			if (OptionState::Yes == before)
			{
				SendOption(Constants::WONT, Constants::COM_PORT_OPTION);
			}
			LogWarning(Channel::Serial, "The network adapter refused RFC2217, so the app cannot set its serial line. Set the adapter to 9600 baud, 8 data bits, no parity and 1 stop bit, or set it to use RFC2217");
			return;
		}

		LogInfo(Channel::Serial, "The network adapter uses RFC2217");
		if (OptionState::No == before)
		{
			SendOption(Constants::WILL, Constants::COM_PORT_OPTION);
		}

		// Ask for an 8-bit connection in the two directions (RFC 856). Without it, an adapter can
		// add or remove a zero byte after each 0x0D.
		if (OptionState::No == m_LocalBinary)
		{
			m_LocalBinary = OptionState::Requested;
			SendOption(Constants::WILL, Constants::BINARY_OPTION);
		}
		if (OptionState::No == m_RemoteBinary)
		{
			m_RemoteBinary = OptionState::Requested;
			SendOption(Constants::DO, Constants::BINARY_OPTION);
		}

		SendAllSettings();
	}

	void ProtocolHandler::HandleCommand(uint8_t command, std::span<const uint8_t> params)
	{
		LogTrace(Channel::Serial, [command, &params] { return std::format("RFC2217 command 0x{:02X} received with {} parameters", command, params.size()); });

		if (command < Constants::SERVER_OFFSET)
		{
			return;
		}

		switch (const uint8_t base_command = command - Constants::SERVER_OFFSET; base_command)
		{
		case Constants::SET_BAUDRATE:
		case Constants::SET_DATASIZE:
		case Constants::SET_PARITY:
		case Constants::SET_STOPSIZE:
		case Constants::SET_CONTROL:
			CheckSetting(base_command, params);
			break;
		case Constants::FLOWCONTROL_SUSPEND:
			SetSuspended(true);
			break;
		case Constants::FLOWCONTROL_RESUME:
			SetSuspended(false);
			break;
		default:
			// Line and modem states, and commands that the app does not use.
			break;
		}
	}

	void ProtocolHandler::CheckSetting(uint8_t command, std::span<const uint8_t> params) const
	{
		const auto wanted = EncodeSetting(command);
		if (params.size() != wanted.size())
		{
			LogWarning(Channel::Serial, std::format("The network adapter sent an RFC2217 answer about the {} that has {} byte(s), not {}", SettingName(command), params.size(), wanted.size()));
			return;
		}

		// SET-CONTROL answers also report the break, DTR, RTS and inbound flow control states.
		if ((Constants::SET_CONTROL == command) && ((0 == params[0]) || (3 < params[0])))
		{
			return;
		}

		if (std::ranges::equal(params, wanted))
		{
			LogDebug(Channel::Serial, [command, &params] { return std::format("The network adapter uses this {}: {}", SettingName(command), DescribeValue(command, params)); });
			return;
		}

		LogWarning(Channel::Serial, std::format("The network adapter did not accept a setting of the serial line. The {} is {}, but the pool controller needs {}. Change the settings of the adapter",
			SettingName(command), DescribeValue(command, params), DescribeValue(command, wanted)));
	}

	void ProtocolHandler::SetSuspended(bool is_suspended)
	{
		if (std::exchange(m_IsSuspended, is_suspended) == is_suspended)
		{
			return;
		}

		if (is_suspended)
		{
			LogWarning(Channel::Serial, "The network adapter asked the app to stop sending. The app discards its messages until the adapter is ready");
		}
		else
		{
			LogInfo(Channel::Serial, "The network adapter is ready again; the app sends its messages");
		}
	}

}
// namespace AqualinkAutomate::Serial::RFC2217
