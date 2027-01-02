#include "management.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "control_task.h"
#include "cores.h"
#include "network.h"
#include "settings_store.h"
#include "shared_state.h"
#include "trace.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr uint32_t GOOD_START_S{ 60 };
		constexpr uint64_t RESTART_DELAY_US{ 700'000 };

		// Share of the time that a core had nothing to do, since the last call.
		unsigned IdlePercent(BaseType_t core)
		{
			struct Measurement
			{
				uint64_t at_us{ 0 };
				uint32_t idle{ 0 };
				unsigned percent{ 0 };
			};
			static std::array<Measurement, portNUM_PROCESSORS> measurements{};

			auto& last = measurements[static_cast<std::size_t>(core)];
			const auto now_us = NowUs();
			if ((now_us - last.at_us) >= 1'000'000)
			{
				const auto idle = static_cast<uint32_t>(ulTaskGetIdleRunTimeCounterForCore(core));
				const auto percent = (static_cast<uint64_t>(idle - last.idle) * 100) / (now_us - last.at_us);
				last = { now_us, idle, static_cast<unsigned>(std::min<uint64_t>(100, percent)) };
			}
			return last.percent;
		}

		bool IsWaitingForProof()
		{
			esp_ota_img_states_t state{};
			return (ESP_OK == esp_ota_get_state_partition(esp_ota_get_running_partition(), &state)) && (ESP_OTA_IMG_PENDING_VERIFY == state);
		}

		void RunKeeper(void*)
		{
			auto& shared = SharedState::Instance();
			bool is_proved = !IsWaitingForProof();

			while (true)
			{
				StoredSettings settings;
				if (WaitForSettings(settings))
				{
					Trace::ScopedZone zone(Trace::Zone::SaveSettings, Trace::Track::Keeper);
					SettingsStore::Save(settings);
				}
				shared.KeeperSeconds = static_cast<uint32_t>(NowMs() / 1'000);

				// A new firmware that restarts before this point is replaced by the old one.
				if (!is_proved && (GOOD_START_S <= shared.KeeperSeconds))
				{
					is_proved = (ESP_OK == esp_ota_mark_app_valid_cancel_rollback());
				}
			}
		}
	}

	void RestartSoon()
	{
		// The answer to the web page goes out first.
		static esp_timer_handle_t timer{ nullptr };
		if (nullptr == timer)
		{
			esp_timer_create_args_t arguments{};
			arguments.callback = [](void*) { esp_restart(); };
			ESP_ERROR_CHECK(esp_timer_create(&arguments, &timer));
		}
		esp_timer_start_once(timer, RESTART_DELAY_US);
	}

	void StartKeeper()
	{
		xTaskCreatePinnedToCore(RunKeeper, "keeper", 4'096, nullptr, KEEPER_PRIORITY, nullptr, OTHER_CORE);
	}

	std::size_t WriteFullState(std::span<char> buffer)
	{
		constexpr std::string_view START{ "{\"app\":" };
		if (buffer.size() < (START.size() + 1))
		{
			return 0;
		}
		std::memcpy(buffer.data(), START.data(), START.size());

		std::size_t size = AppCopy()->WriteState(buffer.subspan(START.size()));
		if (0 == size)
		{
			return 0;
		}
		size += START.size();

		const auto network = Network::Status();
		const auto room = buffer.size() - size;
		const int written = std::snprintf(buffer.data() + size, room,
			",\"board\":{\"kind\":\"%s\",\"version\":\"%s\",\"up_s\":%lu,\"idle_percent\":%u,\"safety_idle_percent\":%u,\"free_heap\":%lu,\"lowest_heap\":%lu,"
			"\"stress\":%s,\"last_reset\":%d,\"network\":{\"mode\":\"%s\",\"address\":\"%s\"}}}",
			CONFIG_IDF_TARGET, esp_app_get_description()->version, static_cast<unsigned long>(NowMs() / 1'000), IdlePercent(OTHER_CORE), IdlePercent(SAFETY_CORE),
			static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), static_cast<unsigned long>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
			SharedState::Instance().StressIsOn ? "true" : "false", static_cast<int>(esp_reset_reason()), network.mode, network.address.data());

		return ((0 > written) || (static_cast<std::size_t>(written) >= room)) ? 0 : (size + static_cast<std::size_t>(written));
	}

	const char* RunCommand(std::string_view text)
	{
		if (("stress 1" == text) || ("stress 0" == text))
		{
			SharedState::Instance().StressIsOn = text.ends_with('1');
			return "ok";
		}
		if (text.starts_with("wifi "))
		{
			return Network::Join(text.substr(5));
		}
		if (text.starts_with("pin "))
		{
			return SettingsStore::ChangePin(text.substr(4)) ? "ok" : "a PIN has 6 digits";
		}
		if ("restart" == text)
		{
			RestartSoon();
			return "ok";
		}
		if ("factory_reset" == text)
		{
			SettingsStore::Clear();
			RestartSoon();
			return "ok";
		}
		return AskControl(text);
	}

}
// namespace HeaterBridge
