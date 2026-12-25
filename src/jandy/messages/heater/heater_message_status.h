#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "messages/heater/heater_message.h"

namespace AqualinkAutomate::Messages
{

	// A heater's reply to the master's Heater_Request. The state and the faults are bitfields, and what the
	// bits mean depends on the class of heater. The reply is addressed to the master and does
	// not name the heater, so the bits are decoded by HeaterDevice.
	class HeaterMessage_Status : public HeaterMessage, public Interfaces::IMessageSignalRecv<HeaterMessage_Status>
	{
	public:
		static const uint8_t Index_StateBits = 4;
		static const uint8_t Index_MeasuredTemperature = 5;
		static const uint8_t Index_FaultBits = 6;

	public:
		HeaterMessage_Status() noexcept;
		~HeaterMessage_Status() override = default;
		uint8_t StateBits() const;

		// The water temperature that an LX heater measures. The other heaters send 0.
		uint8_t MeasuredTemperature() const;

		uint8_t FaultBits() const;
		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		uint8_t m_StateBits{ 0 };
		uint8_t m_MeasuredTemperature{ 0 };
		uint8_t m_FaultBits{ 0 };
	};

}
// namespace AqualinkAutomate::Messages
