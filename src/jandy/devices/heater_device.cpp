#include <array>
#include <cstddef>
#include <format>
#include <source_location>
#include <string>
#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "devices/device_status.h"
#include "devices/heater_device.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{
	namespace
	{
		constexpr uint8_t STATE_RUNNING{ 0x08 };
		constexpr uint8_t STATE_OFFLINE{ 0x10 };

		// Together with STATE_RUNNING: a heat pump sends 0x48 when it heats and 0x68 when it cools. This
		// comes from logs of the AqualinkD project. We did not check it with a real heat pump.
		constexpr uint8_t STATE_HEAT_PUMP_COOLING{ 0x20 };

		using enum Kernel::HeaterFaults;

		// The meaning of each fault bit, from bit 0 up. The three heater classes send the same
		// frame but label the bits differently (docs/alwin32/heaters.md section 5d and
		// docs/alwin32/aquatemp-wtrmatic.md); Unknown marks a bit with no documented meaning.
		using FaultTable = std::array<Kernel::HeaterFaults, 8>;
		constexpr FaultTable LX_FAULTS{ PressureSwitch, HighLimit, ExternalSwitch1, AirFlowSwitch, Unknown, GasSwitch, ExternalSwitch2, TemperatureSensor };
		constexpr FaultTable LXI_FAULTS{ WaterSensorShorted, WaterSensorOpen, WaterTooHot, FieldInterlock, HighLimit, AirSensorShorted, Unknown, Unknown };
		constexpr FaultTable HEAT_PUMP_FAULTS{ WaterSensorShorted, WaterSensorOpen, WaterTooHot, LowRefrigerantPressure, HighRefrigerantPressure, CoilSensorShorted, CoilSensorOpen, Unknown };

		const FaultTable& FaultsFor(DeviceClasses heater_class)
		{
			switch (heater_class)
			{
			case DeviceClasses::LX_Heater:
				return LX_FAULTS;

			case DeviceClasses::HeatPump:
				return HEAT_PUMP_FAULTS;

			default:
				return LXI_FAULTS;
			}
		}

		Kernel::HeaterReport DecodeReport(DeviceClasses heater_class, const Messages::HeaterMessage_Status& msg)
		{
			Kernel::HeaterReport report;
			report.IsRunning = (0 != (msg.StateBits() & STATE_RUNNING));

			report.IsCooling = report.IsRunning && (DeviceClasses::HeatPump == heater_class) && (0 != (msg.StateBits() & STATE_HEAT_PUMP_COOLING));

			const auto& faults = FaultsFor(heater_class);
			for (std::size_t bit = 0; bit < faults.size(); ++bit)
			{
				if (0 != (msg.FaultBits() & (1U << bit)))
				{
					report.Faults.insert(faults[bit]);
				}
			}

			if (0 != (msg.StateBits() & STATE_OFFLINE))
			{
				report.Faults.insert(Offline);
			}

			return report;
		}
	}
	// unnamed namespace

	HeaterDevice::HeaterDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator) :
		JandyDevice(device_id),
		Capabilities::Restartable(HEATER_TIMEOUT_DURATION),
		Capabilities::CommsReporting(Capabilities::CommsDeviceKind::Heater, device_id->Id()()),
		m_OperatingMode(std::make_pair(Messages::HeaterOperatingModes::Unknown, std::chrono::system_clock::now())),
		m_PoolSetpoint(std::make_pair(0, std::chrono::system_clock::now())),
		m_SpaSetpoint(std::make_pair(0, std::chrono::system_clock::now())),
		m_WaterTemperature(std::make_pair(0, std::chrono::system_clock::now())),
		m_DataHub(hub_locator.Find<Kernel::DataHub>())
	{
		// Neither slot can filter on our id: replies are addressed to the master, and a request
		// to another heater ends our turn to reply.
		m_SlotManager.RegisterSlot<Messages::HeaterMessage_Request>([this](const Messages::HeaterMessage_Request& msg) { Slot_Heater_Request(msg); });
		m_SlotManager.RegisterSlot<Messages::HeaterMessage_Status>([this](const Messages::HeaterMessage_Status& msg) { Slot_Heater_Status(msg); });
	}

	nlohmann::json HeaterDevice::DescribeReadings() const
	{
		nlohmann::json readings{ { "mode", std::string(magic_enum::enum_name(m_OperatingMode.first)) } };
		if (m_Report.has_value())
		{
			readings["heating"] = m_Report->IsRunning && !m_Report->IsCooling;
			readings["cooling"] = m_Report->IsCooling;
			readings["faults"] = nlohmann::json::array();
			for (const auto fault : m_Report->Faults)
			{
				readings["faults"].push_back(std::string(magic_enum::enum_name(fault)));
			}
		}
		return readings;
	}

	void HeaterDevice::WatchdogTimeoutOccurred()
	{
		LogWarning(Channel::Devices, [this]() { return std::format("Heater (0x{:02x}): Watchdog timeout occurred - marking device as having lost communications.", DeviceId().Id()()); });

		// Publish a LostComms status so downstream consumers (WebSocket/MQTT/diagnostics)
		// can observe that this critical equipment device has gone silent on the bus.
		Status(Devices::DeviceStatus_LostComms{});
		ReportCommsLost();

		if (m_Report.has_value())
		{
			m_Report.reset();
			PublishReport();
		}
	}

	HeaterDevice::TimestampedMode HeaterDevice::OperatingMode() const
	{
		return m_OperatingMode;
	}

	HeaterDevice::TimestampedTemp HeaterDevice::PoolSetpoint() const
	{
		return m_PoolSetpoint;
	}

	HeaterDevice::TimestampedTemp HeaterDevice::SpaSetpoint() const
	{
		return m_SpaSetpoint;
	}

	HeaterDevice::TimestampedTemp HeaterDevice::WaterTemperature() const
	{
		return m_WaterTemperature;
	}

	const std::optional<Kernel::HeaterReport>& HeaterDevice::Report() const
	{
		return m_Report;
	}

	bool HeaterDevice::IsHeatPump() const
	{
		return DeviceClasses::HeatPump == DeviceId().Class();
	}

	void HeaterDevice::Slot_Heater_Request(const Messages::HeaterMessage_Request& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HeaterDevice::Slot_Heater_Request", std::source_location::current());

		m_AwaitingStatus = (msg.Destination().Id() == DeviceId().Id());
		if (!m_AwaitingStatus)
		{
			return;
		}

		LogDebug(Channel::Devices, "Heater device received a HeaterMessage_Request signal.");
		LogDebug(Channel::Devices, [&msg]() { return std::format("Heater Device: mode={}, pool setpoint={}, spa setpoint={}, water temp={}", magic_enum::enum_name(msg.OperatingMode()), msg.PoolSetpoint(), msg.SpaSetpoint(), msg.WaterTemperature()); });

		m_OperatingMode = std::make_pair(msg.OperatingMode(), std::chrono::system_clock::now());
		m_PoolSetpoint = std::make_pair(msg.PoolSetpoint(), std::chrono::system_clock::now());
		m_SpaSetpoint = std::make_pair(msg.SpaSetpoint(), std::chrono::system_clock::now());
		m_WaterTemperature = std::make_pair(msg.WaterTemperature(), std::chrono::system_clock::now());

		// The watchdog is not kicked here: the panel also addresses heaters that do not exist.
	}

	void HeaterDevice::Slot_Heater_Status(const Messages::HeaterMessage_Status& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HeaterDevice::Slot_Heater_Status", std::source_location::current());

		if (!std::exchange(m_AwaitingStatus, false))
		{
			return;
		}

		LogDebug(Channel::Devices, [this, &msg]() { return std::format("Heater (0x{:02x}): state=0x{:02x}, measured temperature={}, faults=0x{:02x}", DeviceId().Id()(), msg.StateBits(), msg.MeasuredTemperature(), msg.FaultBits()); });

		m_Report = DecodeReport(DeviceId().Class(), msg);
		Status(Devices::DeviceStatus_Normal{});
		PublishReport();

		// Kick the watchdog to indicate that this device is alive.
		Restartable::Kick();
		ReportCommsActive();
	}

	void HeaterDevice::PublishReport()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HeaterDevice::PublishReport", std::source_location::current());

		if (!m_DataHub)
		{
			return;
		}

		// Applied to every matching entry on each report, because the panel's entries can be
		// discovered after the heater first answers.
		for (const auto& panel_heater : m_DataHub->Heaters())
		{
			if (nullptr != panel_heater && Serves(*panel_heater))
			{
				auto report = m_Report;
				if (report.has_value() && !IsRequestedFor(*panel_heater))
				{
					report->IsRunning = false;
				}
				m_DataHub->UpdateHeaterReport(panel_heater, DeviceId().Id()(), report);
			}
		}
	}

	bool HeaterDevice::Serves(const Kernel::AuxillaryDevice& panel_heater) const
	{
		const std::string label = panel_heater.AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{}).value_or(std::string{});

		// A heat pump has its own entry, which the panel can also call a chiller. A gas heater serves whichever body calls for heat, so
		// its report belongs to both the pool and the spa entry (see IsRequestedFor). Solar has no unit on the bus.
		const bool is_heat_pump_entry = label.contains("Heat Pump") || label.contains("Chiller");
		if (IsHeatPump())
		{
			return is_heat_pump_entry;
		}

		return !is_heat_pump_entry && !label.contains("Solar");
	}

	bool HeaterDevice::IsRequestedFor(const Kernel::AuxillaryDevice& panel_heater) const
	{
		using enum Messages::HeaterOperatingModes;

		if (IsHeatPump())
		{
			return true;
		}

		const auto body = panel_heater.AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{}).value_or(std::string{});
		switch (m_OperatingMode.first)
		{
		case HeatPumpPoolEnabled:
		case HeatPumpHeatingPool:
		case PoolEnabled:
		case HeatingPool:
			return !body.contains("Spa");

		case HeatPumpSpaEnabled:
		case HeatPumpHeatingSpa:
		case SpaEnabled:
		case HeatingSpa:
			return !body.contains("Pool");

		default:
			// The request names no body, so the report counts for both.
			return true;
		}
	}

}
// namespace AqualinkAutomate::Devices
