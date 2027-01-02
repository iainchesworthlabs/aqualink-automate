#pragma once

#include "driver/gpio.h"
#include "driver/uart.h"

// The pins of the heater board, agreed with its design. GPIO4, 5 and 6 are for a later data link to the
// heat pump, and GPIO9 and 10 for the data plug of the gas heater.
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

	// The second pole of each relay.
	inline constexpr gpio_num_t HEAT_PUMP_READ_BACK{ GPIO_NUM_39 };
	inline constexpr gpio_num_t GAS_READ_BACK{ GPIO_NUM_11 };
	inline constexpr int READ_BACK_CLOSED{ 0 };

	// Lights while the panel is heard.
	inline constexpr gpio_num_t PANEL_LIGHT{ GPIO_NUM_43 };

	// Wired network, a W5500 on SPI.
	inline constexpr gpio_num_t ETHERNET_CLOCK{ GPIO_NUM_12 };
	inline constexpr gpio_num_t ETHERNET_INPUT{ GPIO_NUM_13 };
	inline constexpr gpio_num_t ETHERNET_OUTPUT{ GPIO_NUM_14 };
	inline constexpr gpio_num_t ETHERNET_SELECT{ GPIO_NUM_15 };
	inline constexpr gpio_num_t ETHERNET_INTERRUPT{ GPIO_NUM_16 };
	inline constexpr gpio_num_t ETHERNET_RESET{ GPIO_NUM_7 };

}
// namespace HeaterBridge::Pins
