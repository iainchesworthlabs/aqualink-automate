#pragma once

#include <optional>

#include "kernel/auxillary_devices/heater_report.h"

namespace AqualinkAutomate::Devices::Capabilities
{

	// Protocol-agnostic capability for a heater or heat pump that reports its own state and faults.
	class HeaterReporting
	{
	public:
		virtual ~HeaterReporting() = default;

	public:
		// The unit's latest report; empty until it answers and after it goes silent.
		virtual const std::optional<Kernel::HeaterReport>& Report() const = 0;

		virtual bool IsHeatPump() const = 0;
	};

}
// namespace AqualinkAutomate::Devices::Capabilities
