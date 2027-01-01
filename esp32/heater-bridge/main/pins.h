#pragma once

#include "driver/gpio.h"

namespace HeaterBridge::Pins
{

	// Free pins of an ESP32-C6, from its data sheet. Check them against the real board before wiring.
	inline constexpr gpio_num_t BUS_DIRECTION{ GPIO_NUM_2 };
	inline constexpr gpio_num_t BUS_TRANSMIT{ GPIO_NUM_10 };
	inline constexpr gpio_num_t BUS_RECEIVE{ GPIO_NUM_11 };
	inline constexpr gpio_num_t HEAT_PUMP_CONTACT{ GPIO_NUM_18 };
	inline constexpr gpio_num_t GAS_CUT_OFF{ GPIO_NUM_19 };

}
// namespace HeaterBridge::Pins
