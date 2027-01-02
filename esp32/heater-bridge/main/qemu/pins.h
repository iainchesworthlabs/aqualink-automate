#pragma once

#include "driver/gpio.h"
#include "driver/uart.h"

// The ESP32-S3 in Espressif's QEMU. Its first serial port is the cable of the panel.
namespace HeaterBridge::Pins
{

	inline constexpr uart_port_t BUS_PORT{ UART_NUM_0 };
	inline constexpr gpio_num_t BUS_TRANSMIT{ GPIO_NUM_17 };
	inline constexpr gpio_num_t BUS_RECEIVE{ GPIO_NUM_18 };
	inline constexpr gpio_num_t BUS_DIRECTION{ GPIO_NUM_8 };

	// The small panel for demonstrations. Nothing may be connected to these two pins.
	inline constexpr uart_port_t BENCH_PORT{ UART_NUM_1 };
	inline constexpr gpio_num_t BENCH_REQUEST{ GPIO_NUM_3 };
	inline constexpr gpio_num_t BENCH_REPLY{ GPIO_NUM_48 };

	// High closes a contact, but only while the watchdog pin changes at least each half second.
	inline constexpr gpio_num_t HEAT_PUMP_CONTACT{ GPIO_NUM_21 };
	inline constexpr gpio_num_t GAS_CONTACT{ GPIO_NUM_47 };
	inline constexpr gpio_num_t WATCHDOG{ GPIO_NUM_1 };

	// QEMU has no relays and no pull-ups, so the output pins themselves are read.
	inline constexpr gpio_num_t HEAT_PUMP_READ_BACK{ HEAT_PUMP_CONTACT };
	inline constexpr gpio_num_t GAS_READ_BACK{ GAS_CONTACT };
	inline constexpr int READ_BACK_CLOSED{ 1 };

	inline constexpr gpio_num_t PANEL_LIGHT{ GPIO_NUM_43 };

}
// namespace HeaterBridge::Pins
