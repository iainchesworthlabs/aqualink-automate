#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string_view>

#include <nlohmann/json.hpp>

namespace AqualinkAutomate::Kernel
{

	class AuxillaryDevice;

	enum class HeaterFaults
	{
		PressureSwitch,
		HighLimit,
		ExternalSwitch1,
		ExternalSwitch2,
		AirFlowSwitch,
		GasSwitch,
		FieldInterlock,
		TemperatureSensor,
		WaterSensorShorted,
		WaterSensorOpen,
		WaterTooHot,
		AirSensorShorted,
		CoilSensorShorted,
		CoilSensorOpen,
		LowRefrigerantPressure,
		HighRefrigerantPressure,
		Offline,
		Unknown
	};

	// Human-readable ENGLISH name, used in the alert detail text.
	std::string_view HeaterFaultName(HeaterFaults fault);

	// What a heater unit itself reports on the bus, as distinct from HeaterStatuses, which is
	// the panel's view of the thermostat.
	struct HeaterReport
	{
		bool IsRunning{ false };
		bool IsCooling{ false };   // a heat pump that operates as a chiller; IsRunning is then also true
		std::set<HeaterFaults> Faults;

		bool operator==(const HeaterReport&) const = default;
	};

	// The reports behind one panel heater entry, by the bus address of the unit. An empty
	// report is a unit that has reported before and has since gone silent.
	using HeaterReports = std::map<uint8_t, std::optional<HeaterReport>>;

	// Write the heater_running / heater_cooling / heater_faults fields into an object: running if
	// any unit is, with every unit's faults. All are null while no unit is reporting.
	void WriteHeaterReports(nlohmann::json& j, const HeaterReports& reports);

	// As above, reading the reports from a device. Does nothing if no unit has ever reported.
	void WriteHeaterReports(nlohmann::json& j, const AuxillaryDevice& device);

}
// namespace AqualinkAutomate::Kernel
