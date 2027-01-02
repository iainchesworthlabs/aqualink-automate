#pragma once

#include "freertos/FreeRTOS.h"

namespace HeaterBridge
{

	// One core does only the reply to the panel, the safety guard and the heating rules. Everything else
	// runs on the other core: network, web page, flash, USB. On a chip with one core the priorities alone
	// keep that order.
	inline constexpr BaseType_t SAFETY_CORE{ portNUM_PROCESSORS - 1 };
	inline constexpr BaseType_t OTHER_CORE{ 0 };

	// Safety core.
	inline constexpr UBaseType_t GUARD_PRIORITY{ 24 };		// Some microseconds each 10 ms.
	inline constexpr UBaseType_t BUS_PRIORITY{ 22 };
	inline constexpr UBaseType_t CONTROL_PRIORITY{ 10 };

	// Other core. The Wi-Fi driver has 23 there.
	inline constexpr UBaseType_t BENCH_PRIORITY{ 21 };
	inline constexpr UBaseType_t USB_PRIORITY{ 20 };
	inline constexpr UBaseType_t KEEPER_PRIORITY{ 6 };
	inline constexpr UBaseType_t WEB_PRIORITY{ 5 };
	inline constexpr UBaseType_t STRESS_PRIORITY{ 4 };

}
// namespace HeaterBridge
