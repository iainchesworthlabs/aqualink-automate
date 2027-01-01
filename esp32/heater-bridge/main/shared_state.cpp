#include "shared_state.h"

#include <cstdio>
#include <cstring>
#include <new>
#include <string>

#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "network.h"
#include "trace.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr uint32_t REPORT_HEATING{ 0x100 };
		constexpr uint32_t REPORT_OFF_LINE{ 0x200 };
		constexpr uint32_t REPORT_MAY_ANSWER{ 0x400 };
		constexpr uint32_t REPORT_USB_SOURCE{ 0x800 };

		SemaphoreHandle_t app_lock{ nullptr };
		alignas(BridgeApp) uint8_t app_storage[sizeof(BridgeApp)];
		BridgeApp* app{ nullptr };

		// Share of the time that the processor had nothing to do, since the last call.
		unsigned IdlePercent()
		{
			static uint64_t last_us{ 0 };
			static uint32_t last_idle{ 0 };
			static unsigned percent{ 0 };

			const auto now_us = NowUs();
			if ((now_us - last_us) >= 1'000'000)
			{
				const auto idle = static_cast<uint32_t>(ulTaskGetIdleRunTimeCounter());
				percent = static_cast<unsigned>(std::min<uint64_t>(100, (static_cast<uint64_t>(idle - last_idle) * 100) / (now_us - last_us)));
				last_us = now_us;
				last_idle = idle;
			}
			return percent;
		}
	}

	uint64_t NowUs()
	{
		return static_cast<uint64_t>(esp_timer_get_time());
	}

	uint64_t NowMs()
	{
		return NowUs() / 1'000;
	}

	SharedState& SharedState::Instance()
	{
		static SharedState instance;
		return instance;
	}

	void SharedState::PublishReport(const HeaterReport& report, bool may_answer, PanelSource source)
	{
		uint32_t word = report.faults;
		word |= report.heating ? REPORT_HEATING : 0;
		word |= report.off_line ? REPORT_OFF_LINE : 0;
		word |= may_answer ? REPORT_MAY_ANSWER : 0;
		word |= (PanelSource::UsbBridge == source) ? REPORT_USB_SOURCE : 0;
		m_Report.store(word, std::memory_order_relaxed);
	}

	HeaterReport SharedState::Report() const
	{
		const auto word = m_Report.load(std::memory_order_relaxed);
		return { 0 != (word & REPORT_HEATING), 0 != (word & REPORT_OFF_LINE), static_cast<uint8_t>(word & 0xFF) };
	}

	bool SharedState::MayAnswer() const
	{
		return 0 != (m_Report.load(std::memory_order_relaxed) & REPORT_MAY_ANSWER);
	}

	PanelSource SharedState::Source() const
	{
		return (0 != (m_Report.load(std::memory_order_relaxed) & REPORT_USB_SOURCE)) ? PanelSource::UsbBridge : PanelSource::BenchPanel;
	}

	LinkSnapshot SharedState::Link()
	{
		portENTER_CRITICAL(&m_LinkLock);
		const auto copy = m_Link;
		portEXIT_CRITICAL(&m_LinkLock);
		return copy;
	}

	void LockedApp::Create(const StoredSettings& settings)
	{
		app_lock = xSemaphoreCreateMutex();
		app = new (app_storage) BridgeApp(settings);
	}

	LockedApp::LockedApp()
	{
		xSemaphoreTake(app_lock, portMAX_DELAY);
	}

	LockedApp::~LockedApp()
	{
		xSemaphoreGive(app_lock);
	}

	BridgeApp* LockedApp::operator->() const
	{
		return app;
	}

	std::size_t WriteFullState(std::span<char> buffer)
	{
		constexpr std::string_view START{ "{\"app\":" };
		if (buffer.size() < (START.size() + 1))
		{
			return 0;
		}
		std::memcpy(buffer.data(), START.data(), START.size());

		std::size_t size = 0;
		{
			LockedApp locked;
			size = locked->WriteState(buffer.subspan(START.size()));
		}
		if (0 == size)
		{
			return 0;
		}
		size += START.size();

		const auto network = Network::Status();
		const auto room = buffer.size() - size;
		const int written = std::snprintf(buffer.data() + size, room,
			",\"board\":{\"up_s\":%lu,\"idle_percent\":%u,\"free_heap\":%lu,\"lowest_heap\":%lu,\"stress\":%s,\"last_reset\":%d,"
			"\"network\":{\"mode\":\"%s\",\"address\":\"%s\"}}}",
			static_cast<unsigned long>(NowMs() / 1'000), IdlePercent(), static_cast<unsigned long>(esp_get_free_heap_size()),
			static_cast<unsigned long>(esp_get_minimum_free_heap_size()), SharedState::Instance().StressIsOn ? "true" : "false",
			static_cast<int>(esp_reset_reason()), network.mode, network.address.data());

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

		const char* result = nullptr;
		{
			LockedApp locked;
			result = locked->Command(text);
			Trace::Enable(locked->Settings().profiling);
		}
		return result;
	}

}
// namespace HeaterBridge
