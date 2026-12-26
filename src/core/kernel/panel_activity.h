#pragma once

#include <cstdint>

namespace AqualinkAutomate::Kernel
{

	// Something that the panel does by itself, and that a user could take for a fault or for a command
	// that nobody gave. DataHub::PanelActivity() decides which one is in progress.
	//
	// To add one: add a value here, recognise it in DataHub::PanelActivity(), and give it a text in the
	// web UI (PANEL_ACTIVITY_TEXTS in pool-store.js). The API, MQTT and Home Assistant use these names.
	enum class PanelActivities : uint8_t
	{
		NoActivity,

		// After heating, the panel keeps the water moving so that the heater cools down: when a heater
		// stops by itself, and also when somebody switches the pump or spa mode off.
		HeaterCooldown,

		// With a heater enabled, the panel runs the filter pump for some minutes about once an hour. It
		// measures the water temperature, and then decides if it heats.
		TemperatureCheck
	};

}
// namespace AqualinkAutomate::Kernel
