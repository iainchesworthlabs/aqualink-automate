#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "messages/iaq/iaq_message_main_status.h"
#include "messages/jandy_message_ids.h"
#include "messages/jandy_message_text_helpers.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	namespace
	{
		// Some controller firmware versions append a two-byte sentinel pair after the
		// device-ID list to mark the start of the status fields (legacy format).
		constexpr uint8_t SENTINEL_BYTE_FIRST{ 0x0e };
		constexpr uint8_t SENTINEL_BYTE_SECOND{ 0x0f };

		// The status values a current-format frame can carry, by the ID that announces each one.
		// Captures from an RS-8 Combo carry 0x00-0x07, 0x0e, 0x0f and 0x1a always, and 0x08 only
		// while the pump runs. The meanings of 0x0e, 0x0f and 0x1a come from the training emulator of
		// the manufacturer (revision T.0.1). The first two agree with the captures (Combo, Celsius).
		enum class MainStatusFields : uint8_t
		{
			Pump = 0x00,
			PoolHeater = 0x01,
			SpaMode = 0x02,
			SpaHeater = 0x03,
			SolarHeater = 0x04,
			PoolSetpoint = 0x05,
			SpaSetpoint = 0x06,
			AirTemp = 0x07,
			WaterTemp = 0x08,
			WaterTempAlt = 0x09,   // The spa on a panel with two pumps (training emulator). Not yet seen on other panels.
			PanelType = 0x0e,
			TemperatureUnits = 0x0f,
			// The set points of a panel with one body of water, in place of 0x01 to 0x06 (training emulator).
			OnlyHeater1 = 0x11,
			OnlySetpoint1 = 0x12,
			OnlyHeater2 = 0x13,
			OnlySetpoint2 = 0x14,
			FreezeProtection = 0x1a
		};

		constexpr std::size_t FIELD_WIDTH_FLAG{ 1 };
		constexpr std::size_t FIELD_WIDTH_TEMPERATURE{ 2 };

		constexpr std::size_t FieldWidth(MainStatusFields field)
		{
			const bool is_temperature = (MainStatusFields::PoolSetpoint <= field && field <= MainStatusFields::WaterTempAlt)
				|| (MainStatusFields::OnlySetpoint1 == field) || (MainStatusFields::OnlySetpoint2 == field);
			return is_temperature ? FIELD_WIDTH_TEMPERATURE : FIELD_WIDTH_FLAG;
		}

		constexpr uint8_t UNITS_FAHRENHEIT{ 0x00 };
		constexpr uint8_t UNITS_CELSIUS{ 0x01 };

		// The values are more certain than the units field, which no capture shows on a Fahrenheit
		// panel: a setpoint above 40 (the Celsius maximum, 104F) or a measured temperature above 60
		// can only be Fahrenheit.
		constexpr uint16_t MAX_SETPOINT_CELSIUS{ 40 };
		constexpr uint16_t MAX_MEASURED_CELSIUS{ 60 };

		// A water temperature of 0x0000/0x0001 means "no reading", never a real temperature.
		constexpr uint16_t WATER_TEMP_NO_READING_MAX{ 0x0001 };

		// Convert raw MainStatus heater byte to HeaterStatuses enum.
		// Protocol values: 0x00=off, 0x01=heating, 0x03=enabled (standby).
		constexpr Kernel::HeaterStatuses RawToHeaterStatus(uint8_t raw)
		{
			using enum Kernel::HeaterStatuses;

			switch (raw)
			{
			case 0x00: return Off;
			case 0x01: return Heating;
			case 0x03: return Enabled;
			default:   return Unknown;
			}
		}

		constexpr std::optional<Kernel::PoolConfigurations> RawToPoolConfiguration(uint8_t raw)
		{
			using enum Kernel::PoolConfigurations;

			switch (raw)
			{
			case 0x00: return DualBody_SharedEquipment;   // "Combo"
			case 0x01: return SingleBody;                 // "Only"
			case 0x02: return DualBody_DualEquipment;     // "Dual"
			default:   return std::nullopt;
			}
		}
	}
	// anonymous namespace

	IAQMessage_MainStatus::IAQMessage_MainStatus() noexcept :
		IAQMessage(JandyMessageIds::IAQ_MainStatus),
		Interfaces::IMessageSignalRecv<IAQMessage_MainStatus>()
	{
	}


	const std::vector<uint8_t>& IAQMessage_MainStatus::RawPayload() const
	{
		return m_RawPayload;
	}

	bool IAQMessage_MainStatus::PumpOn() const
	{
		return m_PumpOn;
	}

	bool IAQMessage_MainStatus::SpaMode() const
	{
		return m_SpaMode;
	}

	bool IAQMessage_MainStatus::ReportsSpaMode() const
	{
		return std::ranges::contains(m_DeviceIds, std::to_underlying(MainStatusFields::SpaMode));
	}

	std::optional<Kernel::Temperature> IAQMessage_MainStatus::PoolTemperature() const
	{
		return m_PoolTemp;
	}

	std::optional<Kernel::Temperature> IAQMessage_MainStatus::SpaTemperature() const
	{
		return m_SpaTemp;
	}

	std::optional<Kernel::Temperature> IAQMessage_MainStatus::AirTemperature() const
	{
		return m_AirTemp;
	}

	std::optional<Kernel::Temperature> IAQMessage_MainStatus::PoolSetpoint() const
	{
		return m_PoolSetpoint;
	}

	std::optional<Kernel::Temperature> IAQMessage_MainStatus::SpaSetpoint() const
	{
		return m_SpaSetpoint;
	}

	std::optional<Kernel::Temperature> IAQMessage_MainStatus::SecondPoolSetpoint() const
	{
		return m_SecondPoolSetpoint;
	}

	std::optional<bool> IAQMessage_MainStatus::PoolHeater2Enabled() const
	{
		return m_PoolHeater2Enabled;
	}

	std::optional<Kernel::Temperature> IAQMessage_MainStatus::HeaterSetpoint() const
	{
		return m_HeaterSetpoint;
	}

	Kernel::HeaterStatuses IAQMessage_MainStatus::PoolHeaterStatus() const
	{
		return m_PoolHeaterStatus;
	}

	Kernel::HeaterStatuses IAQMessage_MainStatus::SpaHeaterStatus() const
	{
		return m_SpaHeaterStatus;
	}

	Kernel::HeaterStatuses IAQMessage_MainStatus::SolarHeaterStatus() const
	{
		return m_SolarHeaterStatus;
	}

	std::optional<Kernel::PoolConfigurations> IAQMessage_MainStatus::PoolConfiguration() const
	{
		return m_PoolConfiguration;
	}

	std::optional<bool> IAQMessage_MainStatus::FreezeProtectionActive() const
	{
		return m_FreezeProtectionActive;
	}

	std::optional<Kernel::TemperatureUnits> IAQMessage_MainStatus::TemperatureUnits() const
	{
		return m_TemperatureUnits;
	}

	const std::vector<uint8_t>& IAQMessage_MainStatus::DeviceIds() const
	{
		return m_DeviceIds;
	}

	std::string IAQMessage_MainStatus::ToString() const
	{
		auto temp_str = [](const std::optional<Kernel::Temperature>& temp)
		{
			return temp.has_value() ? std::format("{:.1f}C", temp->InCelsius().value()) : "n/a";
		};

		std::string heater_str;
		if (m_HeaterSetpoint.has_value())
		{
			heater_str = std::format(", Heater Setpoint: {:.1f}C", m_HeaterSetpoint->InCelsius().value());
		}

		return std::format(
			"Packet: {} || Pump: {}, Spa Mode: {}, Pool: {}, Spa: {}, Air: {}, PoolHeat: {}, SpaHeat: {}, Solar: {}{}",
			IAQMessage::ToString(),
			m_PumpOn ? "ON" : "OFF",
			m_SpaMode ? "ON" : "OFF",
			temp_str(m_PoolTemp),
			temp_str(m_SpaTemp),
			temp_str(m_AirTemp),
			magic_enum::enum_name(m_PoolHeaterStatus),
			magic_enum::enum_name(m_SpaHeaterStatus),
			magic_enum::enum_name(m_SolarHeaterStatus),
			heater_str
		);
	}

	bool IAQMessage_MainStatus::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		return false;
	}

	bool IAQMessage_MainStatus::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&message_bytes]() { return std::format("Deserialising {} bytes from span into IAQMessage_MainStatus type", message_bytes.size()); });

		if (message_bytes.size() <= JandyMessage::PACKET_HEADER_LENGTH + JandyMessage::PACKET_FOOTER_LENGTH)
		{
			LogDebug(Channel::Messages, "IAQMessage_MainStatus is too short to contain any payload.");
			return false;
		}

		// Extract raw payload (between the header and the footer) in a single allocation.
		const std::size_t payload_length = message_bytes.size() - JandyMessage::PACKET_HEADER_LENGTH - JandyMessage::PACKET_FOOTER_LENGTH;
		m_RawPayload.reserve(payload_length);
		m_RawPayload.assign(
			message_bytes.begin() + JandyMessage::PACKET_HEADER_LENGTH,
			message_bytes.end() - JandyMessage::PACKET_FOOTER_LENGTH);

		const auto& payload = m_RawPayload;
		const size_t payload_size = payload.size();
		size_t pos = 0;

		// Byte 0: number of IDs that follow.
		if (pos >= payload_size)
		{
			LogDebug(Channel::Messages, "IAQMessage_MainStatus payload too short for device count.");
			return false;
		}

		const uint8_t device_count = payload[pos++];

		// Read exactly device_count device IDs.
		// NOTE: 0x0e and 0x0f are valid IDs (e.g. RS-8 Combo), so they cannot be used as
		// sentinel markers to find the end of the list.
		m_DeviceIds.clear();

		if (pos + device_count > payload_size)
		{
			LogDebug(Channel::Messages, [device_count]() { return std::format("IAQMessage_MainStatus payload too short for {} device IDs.", device_count); });
			return false;
		}

		if (0 == device_count)
		{
			LogDebug(Channel::Messages, "IAQMessage_MainStatus announces no status fields.");
			return false;
		}

		m_DeviceIds.reserve(device_count);
		for (uint8_t i = 0; i < device_count; ++i)
		{
			m_DeviceIds.push_back(payload[pos++]);
		}

		// Some controller firmware versions append a sentinel pair after the device
		// IDs. If present, skip it so we reach the status fields correctly.
		const bool has_sentinel = (pos + 1 < payload_size && payload[pos] == SENTINEL_BYTE_FIRST && payload[pos + 1] == SENTINEL_BYTE_SECOND);
		if (has_sentinel)
		{
			pos += 2;
		}

		LogTrace(Channel::Messages, [device_count, has_sentinel, pos]() { return std::format("IAQMessage_MainStatus: device_count={}, sentinel={}, status_offset={}",
			device_count, has_sentinel, pos); });

		if (has_sentinel)
		{
			if (!DeserializeLegacyStatus(payload, pos))
			{
				return false;
			}
		}
		else
		{
			if (!DeserializeCurrentStatus(payload, pos))
			{
				return false;
			}
		}

		LogDebug(Channel::Messages, [this]() {
			auto temp_str = [](const std::optional<Kernel::Temperature>& temp)
			{
				return temp.has_value() ? std::format("{:.1f}C", temp->InCelsius().value()) : "n/a";
			};

			return std::format(
				"Deserialised IAQMessage_MainStatus: Pump={}, SpaMode={}, Pool={}, Spa={}, Air={}, PoolHeat={}, SpaHeat={}, Solar={}",
				m_PumpOn, m_SpaMode,
				temp_str(m_PoolTemp),
				temp_str(m_SpaTemp),
				temp_str(m_AirTemp),
				magic_enum::enum_name(m_PoolHeaterStatus),
				magic_enum::enum_name(m_SpaHeaterStatus),
				magic_enum::enum_name(m_SolarHeaterStatus)
			); });

		return true;
	}

	bool IAQMessage_MainStatus::DeserializeLegacyStatus(const std::vector<uint8_t>& payload, std::size_t& pos)
	{
		const size_t payload_size = payload.size();

		auto read_temp_be = [&payload, &pos](double scale)
		{
			const uint16_t raw = (static_cast<uint16_t>(payload[pos]) << 8) | static_cast<uint16_t>(payload[pos + 1]);
			pos += 2;
			return Kernel::Temperature::ConvertToTemperatureInCelsius(raw * scale);
		};

		// Legacy format (smaller panels with sentinel):
		//   pump(1), spa_mode(1), unknown(2), temps in BE deci-Celsius (÷10)
		if (pos + 4 > payload_size)
		{
			LogDebug(Channel::Messages, "IAQMessage_MainStatus payload too short for legacy status flags.");
			return false;
		}

		m_PumpOn = (payload[pos++] != 0x00);
		m_SpaMode = (payload[pos++] != 0x00);
		pos += 2; // Skip 2 unknown bytes

		if (pos + 6 > payload_size)
		{
			LogDebug(Channel::Messages, "IAQMessage_MainStatus payload too short for legacy temperature data.");
			return false;
		}

		m_PoolTemp = read_temp_be(0.1);
		m_SpaTemp = read_temp_be(0.1);
		m_AirTemp = read_temp_be(0.1);

		// In legacy format, extra bytes after the three temperatures
		// are the heater setpoint (when a heater device ID is present).
		if (pos + 2 <= payload_size)
		{
			m_HeaterSetpoint = read_temp_be(0.1);
		}
		else
		{
			m_HeaterSetpoint = std::nullopt;
		}

		return true;
	}

	bool IAQMessage_MainStatus::DeserializeCurrentStatus(const std::vector<uint8_t>& payload, std::size_t& pos)
	{
		// The IDs name the values that follow, in the same order. The controller omits the IDs
		// of equipment it does not have (and of a water sensor with no flow), so the position of
		// a value depends on the ID list and must never be assumed.
		std::optional<uint16_t> pool_setpoint_raw;
		std::optional<uint16_t> spa_setpoint_raw;
		std::optional<uint16_t> second_setpoint_raw;
		std::optional<uint16_t> air_raw;
		std::optional<uint16_t> water_raw;
		std::optional<uint16_t> water_alt_raw;
		std::optional<uint16_t> units_raw;

		for (const auto id : m_DeviceIds)
		{
			const auto field = magic_enum::enum_cast<MainStatusFields>(id);
			if (!field.has_value())
			{
				// The width of an unrecognised value is not known, so nothing after it can be located.
				LogTrace(Channel::Messages, [id]() { return std::format("IAQMessage_MainStatus: stopping at unrecognised field 0x{:02x}", id); });
				break;
			}

			const std::size_t width = FieldWidth(field.value());
			if (pos + width > payload.size())
			{
				LogDebug(Channel::Messages, [id]() { return std::format("IAQMessage_MainStatus payload too short for field 0x{:02x}.", id); });
				return false;
			}

			const uint16_t raw = (FIELD_WIDTH_TEMPERATURE == width)
				? static_cast<uint16_t>((static_cast<uint16_t>(payload[pos]) << 8) | static_cast<uint16_t>(payload[pos + 1]))
				: static_cast<uint16_t>(payload[pos]);
			pos += width;

			switch (field.value())
			{
			case MainStatusFields::Pump:         m_PumpOn = (0x00 != raw); break;
			case MainStatusFields::PoolHeater:   m_PoolHeaterStatus = RawToHeaterStatus(static_cast<uint8_t>(raw)); break;
			case MainStatusFields::SpaMode:      m_SpaMode = (0x00 != raw); break;
			case MainStatusFields::SpaHeater:    m_SpaHeaterStatus = RawToHeaterStatus(static_cast<uint8_t>(raw)); break;
			case MainStatusFields::SolarHeater:  m_SolarHeaterStatus = RawToHeaterStatus(static_cast<uint8_t>(raw)); break;
			case MainStatusFields::PoolSetpoint: pool_setpoint_raw = raw; break;
			case MainStatusFields::SpaSetpoint:  spa_setpoint_raw = raw; break;
			case MainStatusFields::AirTemp:      air_raw = raw; break;
			case MainStatusFields::WaterTemp:    water_raw = raw; break;
			case MainStatusFields::WaterTempAlt: water_alt_raw = raw; break;
			case MainStatusFields::PanelType:    m_PoolConfiguration = RawToPoolConfiguration(static_cast<uint8_t>(raw)); break;
			case MainStatusFields::TemperatureUnits: units_raw = raw; break;
			case MainStatusFields::OnlyHeater1:   m_PoolHeaterStatus = RawToHeaterStatus(static_cast<uint8_t>(raw)); break;
			case MainStatusFields::OnlySetpoint1: pool_setpoint_raw = raw; break;
			case MainStatusFields::OnlyHeater2:   m_PoolHeater2Enabled = (0x00 != raw); break;
			case MainStatusFields::OnlySetpoint2: second_setpoint_raw = raw; break;
			case MainStatusFields::FreezeProtection: m_FreezeProtectionActive = (0x00 != raw); break;
			}
		}

		// Temperatures are whole degrees in the controller's own display units.
		const bool is_only_fahrenheit =
			(MAX_SETPOINT_CELSIUS < std::max(pool_setpoint_raw.value_or(0), spa_setpoint_raw.value_or(0))) ||
			(MAX_MEASURED_CELSIUS < std::max({ air_raw.value_or(0), water_raw.value_or(0), water_alt_raw.value_or(0) }));

		if (is_only_fahrenheit || (UNITS_FAHRENHEIT == units_raw))
		{
			m_TemperatureUnits = Kernel::TemperatureUnits::Fahrenheit;
		}
		else if (UNITS_CELSIUS == units_raw)
		{
			m_TemperatureUnits = Kernel::TemperatureUnits::Celsius;
		}

		const bool is_fahrenheit = (Kernel::TemperatureUnits::Fahrenheit == m_TemperatureUnits);
		auto to_temperature = [is_fahrenheit](uint16_t raw)
		{
			return is_fahrenheit
				? Kernel::Temperature::ConvertToTemperatureInFahrenheit(static_cast<double>(raw))
				: Kernel::Temperature::ConvertToTemperatureInCelsius(static_cast<double>(raw));
		};

		m_PoolSetpoint = pool_setpoint_raw.transform(to_temperature);
		m_SpaSetpoint = spa_setpoint_raw.transform(to_temperature);
		m_SecondPoolSetpoint = second_setpoint_raw.transform(to_temperature);
		m_AirTemp = air_raw.transform(to_temperature);

		// The water value is the ACTUAL temperature of whichever body the pump is
		// circulating (spa in spa mode, else pool), so it is only meaningful while the
		// pump runs. The setpoints must never be reported as measured temperatures.
		const auto reading = [](std::optional<uint16_t> raw) { return (raw > WATER_TEMP_NO_READING_MAX) ? raw : std::nullopt; };
		if (Kernel::PoolConfigurations::DualBody_DualEquipment == m_PoolConfiguration)
		{
			// Each body has its own field. The training emulator (RS-2/10 Dual, T.0.1) sends a field
			// some seconds after that pump starts, and until it stops. This includes the time when the
			// spa pump runs on after heating and the panel already reports the spa as off.
			if (const auto raw = reading(water_raw); raw.has_value())
			{
				m_PoolTemp = to_temperature(raw.value());
			}
			if (const auto raw = reading(water_alt_raw); raw.has_value())
			{
				m_SpaTemp = to_temperature(raw.value());
			}
		}
		else if (const auto active_raw = reading(water_alt_raw.has_value() ? water_alt_raw : water_raw); m_PumpOn && active_raw.has_value())
		{
			(m_SpaMode ? m_SpaTemp : m_PoolTemp) = to_temperature(active_raw.value());
		}

		m_HeaterSetpoint = m_SpaMode ? m_SpaSetpoint : m_PoolSetpoint;

		return true;
	}

}
// namespace AqualinkAutomate::Messages
