#pragma once

#include "driver/gpio.h"
#include "driver/uart.h"

// The trial board. These pins are free on an ESP32-C6, from its data sheet. Nothing is connected to them.
namespace HeaterBridge::Pins
{

	inline constexpr uart_port_t BUS_PORT{ UART_NUM_1 };
	inline constexpr gpio_num_t BUS_TRANSMIT{ GPIO_NUM_10 };
	inline constexpr gpio_num_t BUS_RECEIVE{ GPIO_NUM_11 };
	inline constexpr gpio_num_t BUS_DIRECTION{ GPIO_NUM_2 };

	inline constexpr uart_port_t BENCH_PORT{ UART_NUM_0 };
	inline constexpr gpio_num_t BENCH_REQUEST{ GPIO_NUM_21 };
	inline constexpr gpio_num_t BENCH_REPLY{ GPIO_NUM_22 };

	inline constexpr gpio_num_t HEAT_PUMP_CONTACT{ GPIO_NUM_18 };
	inline constexpr gpio_num_t GAS_CONTACT{ GPIO_NUM_19 };
	inline constexpr gpio_num_t WATCHDOG{ GPIO_NUM_20 };

	// There are no relays, so the output pins themselves are read.
	inline constexpr gpio_num_t HEAT_PUMP_READ_BACK{ HEAT_PUMP_CONTACT };
	inline constexpr gpio_num_t GAS_READ_BACK{ GAS_CONTACT };
	inline constexpr int READ_BACK_CLOSED{ 1 };

	inline constexpr gpio_num_t PANEL_LIGHT{ GPIO_NUM_23 };

}
// namespace HeaterBridge::Pins
