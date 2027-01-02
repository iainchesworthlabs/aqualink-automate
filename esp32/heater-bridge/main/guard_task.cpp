#include "guard_task.h"

#include "esp_attr.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "cores.h"
#include "pins.h"
#include "shared_state.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr uint32_t COUNTER_IS_VALID{ 0x48425253 };
		constexpr uint64_t GOOD_RUN_MS{ 10 * 60'000 };

		// Kept over a restart, and lost without power.
		struct RestartCounter
		{
			uint32_t is_valid;
			int faulty_restarts;
		};
		RTC_NOINIT_ATTR RestartCounter restart_counter;

		void CountRestart()
		{
			if (COUNTER_IS_VALID != restart_counter.is_valid)
			{
				restart_counter = { COUNTER_IS_VALID, 0 };
			}

			switch (esp_reset_reason())
			{
			case ESP_RST_PANIC:
			case ESP_RST_INT_WDT:
			case ESP_RST_TASK_WDT:
			case ESP_RST_WDT:
			case ESP_RST_BROWNOUT:
			case ESP_RST_CPU_LOCKUP:
				++restart_counter.faulty_restarts;
				break;
			default:
				break;
			}
		}

		void SetUpOutput(gpio_num_t pin)
		{
			// The pull-down keeps the pin low while the board starts or is reset.
			gpio_config_t config{};
			config.pin_bit_mask = 1ULL << pin;
			config.mode = GPIO_MODE_INPUT_OUTPUT;
			config.pull_down_en = GPIO_PULLDOWN_ENABLE;
			gpio_set_level(pin, 0);
			ESP_ERROR_CHECK(gpio_config(&config));
		}

		void RunGuard(void*)
		{
			auto& shared = SharedState::Instance();
			SafetyGuard guard(restart_counter.faulty_restarts);
			ESP_ERROR_CHECK(esp_task_wdt_add(nullptr));

			auto wake = xTaskGetTickCount();
			while (true)
			{
				vTaskDelayUntil(&wake, pdMS_TO_TICKS(SafetyGuard::CHECK_INTERVAL_MS));
				esp_task_wdt_reset();

				if (shared.SafetyResetWanted.exchange(false))
				{
					restart_counter.faulty_restarts = 0;
					guard.Reset();
				}
				else if ((0 != restart_counter.faulty_restarts) && (SafetyStop::Restarts != guard.Outputs().stop) && (NowMs() >= GOOD_RUN_MS))
				{
					restart_counter.faulty_restarts = 0;
				}

				const auto wishes = shared.Wishes();
				const auto link = shared.Link();
				const bool pump_is_closed = (Pins::READ_BACK_CLOSED == gpio_get_level(Pins::HEAT_PUMP_READ_BACK));
				const bool gas_is_closed = (Pins::READ_BACK_CLOSED == gpio_get_level(Pins::GAS_READ_BACK));

				const auto& outputs = guard.Check({ NowMs(), wishes.at_ms, link.has_answered, link.last_answer_ms, link.request.water_valid, link.request.water,
					wishes.heat_pump, wishes.gas, wishes.gas_permitted, pump_is_closed, gas_is_closed });

				const bool may_close = wishes.is_real_panel;
				gpio_set_level(Pins::HEAT_PUMP_CONTACT, (may_close && outputs.heat_pump_contact) ? 1 : 0);
				gpio_set_level(Pins::GAS_CONTACT, (may_close && outputs.gas_contact) ? 1 : 0);
				gpio_set_level(Pins::WATCHDOG, outputs.watchdog_pulse ? 1 : 0);
				gpio_set_level(Pins::PANEL_LIGHT, link.panel_alive ? 1 : 0);

				// Without the heater board nothing is read back, so the page shows what was asked for.
				shared.PublishGuard({ outputs, outputs.heat_pump_contact });
			}
		}
	}

	void SetUpContacts()
	{
		SetUpOutput(Pins::HEAT_PUMP_CONTACT);
		SetUpOutput(Pins::GAS_CONTACT);
		SetUpOutput(Pins::WATCHDOG);
		SetUpOutput(Pins::PANEL_LIGHT);

		for (const auto& [read_back, contact] : { std::pair{ Pins::HEAT_PUMP_READ_BACK, Pins::HEAT_PUMP_CONTACT }, std::pair{ Pins::GAS_READ_BACK, Pins::GAS_CONTACT } })
		{
			if (read_back != contact)
			{
				gpio_config_t config{};
				config.pin_bit_mask = 1ULL << read_back;
				config.mode = GPIO_MODE_INPUT;
				config.pull_up_en = GPIO_PULLUP_ENABLE;
				ESP_ERROR_CHECK(gpio_config(&config));
			}
		}
		CountRestart();
	}

	void StartGuard()
	{
		xTaskCreatePinnedToCore(RunGuard, "guard", 4'096, nullptr, GUARD_PRIORITY, nullptr, SAFETY_CORE);
	}

}
// namespace HeaterBridge
