#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "interfaces/iserialportprotocol.h"
#include "serial/serial_port_config.h"
#include "serial/rfc2217/rfc2217_constants.h"
#include "serial/rfc2217/rfc2217_types.h"

namespace AqualinkAutomate::Serial::RFC2217
{
	// The client side of RFC 2217. It does not use the socket: it reads the received bytes, and
	// collects the bytes that the port must send to the adapter (see PendingControl()).
	class ProtocolHandler : public Interfaces::ISerialPortProtocol
	{
	public:
		using Clock = std::chrono::steady_clock;

		ProtocolHandler() = default;
		~ProtocolHandler() override = default;

		void Initialize() override;
		void Shutdown() override;

		// These store the setting. The adapter gets it when it agrees to the option, or
		// immediately if it already agreed.
		void set_baud_rate(uint32_t baud_rate) override;
		void set_character_size(uint8_t size) override;
		void set_parity(Serial::Parity parity) override;
		void set_stop_bits(Serial::StopBits stop_bits) override;
		void set_flow_control(Serial::FlowControl flow_control) override;

		// Strip RFC2217/telnet IAC control sequences from a raw inbound socket
		// buffer, compacting the surviving data bytes to the front of the same
		// buffer (in place). Returns the number of data bytes written.  IAC
		// command/subnegotiation bytes are consumed by the state machine and do
		// NOT appear in the output, so they never leak into the Jandy stream.
		[[nodiscard]] std::size_t FilterInboundData(std::span<uint8_t> raw, Clock::time_point now = Clock::now());

		// Single-byte filter step.  Returns the decoded data byte, or nullopt when
		// the byte was consumed as part of an IAC control sequence.
		[[nodiscard]] std::optional<uint8_t> ProcessByte(uint8_t byte);

		// Negotiation and commands that wait to be sent. They must not go between the two bytes
		// of an escaped 0xFF.
		[[nodiscard]] std::span<const uint8_t> PendingControl() const { return m_PendingControl; }
		void ControlSent(std::size_t bytes);

		// The adapter asked us to send nothing, data or commands, until it says otherwise.
		[[nodiscard]] bool IsSuspended() const { return m_IsSuspended; }

		// The adapter agreed to accept the com port commands.
		[[nodiscard]] bool IsAgreed() const { return m_ComPort == OptionState::Yes; }

	private:
		void SendOption(uint8_t verb, uint8_t option);
		void SendCommand(uint8_t command, std::span<const uint8_t> data);
		void SendSetting(uint8_t command);
		void SendAllSettings();
		void QueueControl(std::span<const uint8_t> bytes);

		void HandleOption(uint8_t verb, uint8_t option);
		void HandleLocalOption(OptionState& state, bool is_accepted, uint8_t option);
		void HandleRemoteOption(OptionState& state, bool is_offered, uint8_t option);
		void HandleComPortAnswer(bool is_accepted);

		void HandleCommand(uint8_t command, std::span<const uint8_t> params);
		void CheckSetting(uint8_t command, std::span<const uint8_t> params) const;
		void SetSuspended(bool is_suspended);

		[[nodiscard]] std::vector<uint8_t> EncodeSetting(uint8_t command) const;

		[[nodiscard]] std::optional<uint8_t> ProcessCommand(uint8_t byte);
		[[nodiscard]] std::optional<uint8_t> ProcessIAC(uint8_t byte);
		void ProcessSubneg(uint8_t byte);
		void ProcessSubnegIAC(uint8_t byte);
		void AppendToCommand(uint8_t byte);
		void FinishSubneg();

	private:
		RFC2217::State m_State{ State::DATA };
		uint8_t m_Verb{ 0 };
		std::vector<uint8_t> m_CommandBuffer;
		std::vector<uint8_t> m_PendingControl;

		Serial::SerialPortConfig m_Config{ Serial::SerialPortConfig::JandyDefault() };

		// What we do (WILL) and what the adapter does (DO), for each option that we know.
		OptionState m_ComPort{ OptionState::No };
		OptionState m_LocalBinary{ OptionState::No };
		OptionState m_RemoteBinary{ OptionState::No };
		OptionState m_LocalSuppressGoAhead{ OptionState::No };
		OptionState m_RemoteSuppressGoAhead{ OptionState::No };

		bool m_IsSuspended{ false };
		bool m_IsNoAnswerReported{ false };
		Clock::time_point m_InitializedAt{};

		// Security: Limits, so that a faulty or malicious adapter cannot use up memory or hide
		// the serial data for long.  Only the text of a signature can be longer than a few bytes.
		static constexpr std::size_t MAX_COMMAND_BUFFER_SIZE = 256;
		static constexpr std::size_t MAX_PENDING_CONTROL_SIZE = 1024;

		// An adapter answers in milliseconds.
		static constexpr std::chrono::seconds ANSWER_TIMEOUT{ 5 };
	};

}
// namespace AqualinkAutomate::Serial::RFC2217
