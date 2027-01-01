#pragma once

#include <chrono>
#include <cstdint>

#include "kernel/body_of_water_ids.h"
#include "kernel/data_hub.h"
#include "kernel/panel_set_point.h"

namespace AqualinkAutomate::Devices
{

	// Has the panel reported this setpoint for the pool or the spa, in the units it was sent in,
	// since `since`?
	bool SetpointReported(const Kernel::DataHub& data_hub, Kernel::BodyOfWaterIds body, uint8_t expected, std::chrono::system_clock::time_point since);

	// The same for a temperature in the settings of the panel.
	bool PanelSetPointReported(const Kernel::DataHub& data_hub, Kernel::PanelSetPoint set_point, uint8_t expected, std::chrono::system_clock::time_point since);

}
// namespace AqualinkAutomate::Devices
