#pragma once

namespace AqualinkAutomate::HTTP
{

	enum class WebSocket_EventTypes
	{
		ChemistryUpdate,
		StatisticsUpdate,
		TemperatureUpdate,
		CirculationUpdate,
		PumpUpdate,
		HeaterUpdate,

		SystemStatusChange,
		SystemStateUpdate,
		ButtonStateChange,

		AlertTransition,

		CommandOutcome,

		Unknown
	};

}
// namespace AqualinkAutomate::HTTP
