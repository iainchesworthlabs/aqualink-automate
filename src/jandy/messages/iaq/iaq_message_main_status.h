#pragma once

#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "kernel/auxillary_devices/heater_status.h"
#include "kernel/pool_configurations.h"
#include "kernel/temperature.h"
#include "messages/iaq/iaq_message.h"

namespace AqualinkAutomate::Messages
{

	class IAQMessage_MainStatus : public IAQMessage, public Interfaces::IMessageSignalRecv<IAQMessage_MainStatus>
	{
	public:
		IAQMessage_MainStatus() noexcept;
		~IAQMessage_MainStatus() override = default;
		const std::vector<uint8_t>& RawPayload() const;
		bool PumpOn() const;
		bool SpaMode() const;

		// False when the panel leaves the spa field out of the message.
		bool ReportsSpaMode() const;

		// Actual (measured) temperatures. The current wire format only carries the
		// ACTIVE body's water temperature (and only while the pump is running), so
		// pool/spa are optional: absent means "no reading in this message", never 0.
		std::optional<Kernel::Temperature> PoolTemperature() const;
		std::optional<Kernel::Temperature> SpaTemperature() const;
		std::optional<Kernel::Temperature> AirTemperature() const;

		// Heat setpoints (targets). The current format reports each one the panel has;
		// the legacy format reports only the active body's target (see HeaterSetpoint).
		std::optional<Kernel::Temperature> PoolSetpoint() const;
		std::optional<Kernel::Temperature> SpaSetpoint() const;

		// The active body's target: spa target in spa mode, else pool target.
		std::optional<Kernel::Temperature> SecondPoolSetpoint() const;   // "Temp2", only on a panel with one body of water
		std::optional<bool> PoolHeater2Enabled() const;
		std::optional<Kernel::Temperature> HeaterSetpoint() const;

		// Unknown when the panel does not report that heater.
		Kernel::HeaterStatuses PoolHeaterStatus() const;
		Kernel::HeaterStatuses SpaHeaterStatus() const;
		Kernel::HeaterStatuses SolarHeaterStatus() const;

		// The panel's own settings and state. Absent when the message does not have the field.
		std::optional<Kernel::PoolConfigurations> PoolConfiguration() const;
		std::optional<bool> FreezeProtectionActive() const;

		// The units of the temperatures in this message. Absent when the panel does not send them
		// and the values fit both units.
		std::optional<Kernel::TemperatureUnits> TemperatureUnits() const;

		// The IDs announcing which status values the message carries, in wire order.
		const std::vector<uint8_t>& DeviceIds() const;
		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		// Parse the status/temperature fields for each wire format. Both consume the
		// payload starting at pos (advancing it) and return false on a short payload.
		bool DeserializeLegacyStatus(const std::vector<uint8_t>& payload, std::size_t& pos);
		bool DeserializeCurrentStatus(const std::vector<uint8_t>& payload, std::size_t& pos);

	private:
		std::vector<uint8_t> m_RawPayload;
		bool m_PumpOn{false};
		bool m_SpaMode{false};
		std::optional<Kernel::Temperature> m_PoolTemp;
		std::optional<Kernel::Temperature> m_SpaTemp;
		std::optional<Kernel::Temperature> m_AirTemp;
		std::optional<Kernel::Temperature> m_PoolSetpoint;
		std::optional<Kernel::Temperature> m_SpaSetpoint;
		std::optional<Kernel::Temperature> m_SecondPoolSetpoint;
		std::optional<bool> m_PoolHeater2Enabled;
		std::optional<Kernel::Temperature> m_HeaterSetpoint;
		Kernel::HeaterStatuses m_PoolHeaterStatus{Kernel::HeaterStatuses::Unknown};
		Kernel::HeaterStatuses m_SpaHeaterStatus{Kernel::HeaterStatuses::Unknown};
		Kernel::HeaterStatuses m_SolarHeaterStatus{Kernel::HeaterStatuses::Unknown};
		std::optional<Kernel::PoolConfigurations> m_PoolConfiguration;
		std::optional<bool> m_FreezeProtectionActive;
		std::optional<Kernel::TemperatureUnits> m_TemperatureUnits;
		std::vector<uint8_t> m_DeviceIds;
	};

}
// namespace AqualinkAutomate::Messages
