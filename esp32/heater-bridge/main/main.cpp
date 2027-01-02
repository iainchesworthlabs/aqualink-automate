#include <array>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bench_uart.h"
#include "bus_uart.h"
#include "control_task.h"
#include "cores.h"
#include "guard_task.h"
#include "management.h"
#include "network.h"
#include "settings_store.h"
#include "shared_state.h"
#include "trace.h"
#include "usb_link.h"
#include "web_server.h"

namespace HeaterBridge
{

	namespace
	{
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
	SetUpContacts();

	SettingsStore::Start();
	const auto settings = SettingsStore::Load();
	Trace::Enable(settings.profiling);

	// The safety core.
	StartControl(settings);
	StartGuard();
	StartBusLoop();

	// The other core. The heating works without the network, so the network comes last.
	StartKeeper();
	StartUsbLink();
	StartBenchPanel();
	xTaskCreatePinnedToCore(RunStress, "stress", 4'096, nullptr, STRESS_PRIORITY, nullptr, OTHER_CORE);
	Network::Start();
	StartWebServer();
}
