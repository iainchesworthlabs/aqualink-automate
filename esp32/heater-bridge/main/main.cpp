#include <array>

#include "driver/gpio.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bench_uart.h"
#include "bus_uart.h"
#include "network.h"
#include "pins.h"
#include "settings_store.h"
#include "shared_state.h"
#include "trace.h"
#include "usb_link.h"
#include "web_server.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr UBaseType_t CONTROL_PRIORITY{ 10 };
		constexpr UBaseType_t STRESS_PRIORITY{ 4 };
		constexpr TickType_t CONTROL_INTERVAL{ pdMS_TO_TICKS(100) };

		void SetUpContact(gpio_num_t pin)
		{
			// Low means open. The pull-down keeps it low while the board starts or is reset.
			gpio_config_t config{};
			config.pin_bit_mask = 1ULL << pin;
			config.mode = GPIO_MODE_INPUT_OUTPUT;
			config.pull_down_en = GPIO_PULLDOWN_ENABLE;
			gpio_set_level(pin, 0);
			ESP_ERROR_CHECK(gpio_config(&config));
		}

		void RunControl(void*)
		{
			auto& shared = SharedState::Instance();
			ESP_ERROR_CHECK(esp_task_wdt_add(nullptr));

			auto wake = xTaskGetTickCount();
			while (true)
			{
				vTaskDelayUntil(&wake, CONTROL_INTERVAL);
				esp_task_wdt_reset();

				const auto link = shared.Link();
				StoredSettings settings;
				bool must_save = false;
				{
					Trace::ScopedZone zone(Trace::Zone::Control, Trace::Track::Control);
					LockedApp app;

					// The mock heat pump sees the real level of the pin, not what the program wanted.
					app->HeatPumpContact(1 == gpio_get_level(Pins::HEAT_PUMP_CONTACT));
					app->Update(NowMs(), link);

					const auto& outputs = app->Outputs();
					gpio_set_level(Pins::HEAT_PUMP_CONTACT, outputs.heat_pump_contact ? 1 : 0);
					gpio_set_level(Pins::GAS_CUT_OFF, outputs.gas_cut_off_closed ? 1 : 0);

					settings = app->Settings();
					must_save = app->TakeSettingsChanged();
					if (app->TakeLinkReset())
					{
						shared.LinkResetWanted = true;
						++shared.LinkResets;
					}
					shared.PublishReport(outputs.report, settings.may_answer, app->Source());
				}

				if (must_save)
				{
					// A write to the flash can hold up the whole processor for some milliseconds. The bus
					// loop then drops a reply that would be late.
					Trace::ScopedZone zone(Trace::Zone::SaveSettings, Trace::Track::Control);
					SettingsStore::Save(settings);
				}
			}
		}

		// Does the work of a very busy web page, to prove that the reply time does not depend on it.
		void RunStress(void*)
		{
			static std::array<char, 8'192> buffer{};
			while (true)
			{
				if (!SharedState::Instance().StressIsOn)
				{
					vTaskDelay(pdMS_TO_TICKS(100));
					continue;
				}

				Trace::ScopedZone zone(Trace::Zone::Stress, Trace::Track::Stress);
				for (int i = 0; i < 20; ++i)
				{
					WriteFullState(buffer);
				}
				vTaskDelay(1);
			}
		}
	}

}
// namespace HeaterBridge

extern "C" void app_main()
{
	using namespace HeaterBridge;

	// Both contacts are open before anything else happens.
	SetUpContact(Pins::HEAT_PUMP_CONTACT);
	SetUpContact(Pins::GAS_CUT_OFF);

	SettingsStore::Start();
	const auto settings = SettingsStore::Load();
	Trace::Enable(settings.profiling);
	LockedApp::Create(settings);

	StartBusLoop();
	StartUsbLink();
	StartBenchPanel();
	xTaskCreate(RunControl, "control", 6'144, nullptr, CONTROL_PRIORITY, nullptr);
	xTaskCreate(RunStress, "stress", 4'096, nullptr, STRESS_PRIORITY, nullptr);

	// The heating works without the network, so the network comes last.
	Network::Start();
	StartWebServer();
}
