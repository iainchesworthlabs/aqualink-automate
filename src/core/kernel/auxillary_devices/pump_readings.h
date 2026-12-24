#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include <nlohmann/json.hpp>

#include "kernel/flow_rate.h"

namespace AqualinkAutomate::Kernel
{

	class AuxillaryDevice;

	// The live operating point a variable-speed pump reports. A pump need not report every
	// quantity, so each one is optional; a stopped pump that still reports carries real zeros.
	struct PumpReadings
	{
		std::optional<uint16_t> RPM;
		std::optional<uint16_t> PowerWatts;
		std::optional<FlowRate> Flow;
		std::chrono::system_clock::time_point UpdatedAt;

		// True when the reported quantities match; the time of the report is not compared.
		bool HasSameValues(const PumpReadings& other) const;
	};

	bool IsVariableSpeedPump(const AuxillaryDevice& device);

	// Write the rpm / power_watts / flow_gpm / readings_last_updated fields into an object.
	// Every field is always written, as null when there is no reading, so a consumer can tell
	// "not reporting" from "stopped". Shared by the REST, MQTT and WebSocket payloads.
	void WritePumpReadings(nlohmann::json& j, const std::optional<PumpReadings>& readings);

	// As above, reading the values from a device. Does nothing unless the device is a
	// variable-speed pump.
	void WritePumpReadings(nlohmann::json& j, const AuxillaryDevice& device);

}
// namespace AqualinkAutomate::Kernel
