#include "bus_uart.h"

#include <array>
#include <atomic>

#include "driver/uart.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_intr_alloc.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/uart_ll.h"
#include "soc/gpio_sig_map.h"
#include "soc/uart_periph.h"

#include "bus_listener.h"
#include "cores.h"
#include "pins.h"
#include "shared_state.h"
#include "trace.h"

namespace HeaterBridge
{

	namespace
	{
		using Pins::BUS_PORT;
		constexpr int BAUD_RATE{ 9'600 };

		// The panel must release the link before the reply starts. A late reply is worse than no reply:
		// the panel takes it for the answer of the next device.
		constexpr uint32_t SHORTEST_GAP_US{ 500 };
		constexpr uint32_t LONGEST_GAP_US{ 10'000 };

		struct ReceivedByte
		{
			uint32_t at_us;
			uint8_t value;
		};

		// One writer (the interrupt) and one reader (the loop).
		constexpr uint32_t QUEUE_SIZE{ 256 };
		DRAM_ATTR std::array<ReceivedByte, QUEUE_SIZE> queue{};
		DRAM_ATTR std::atomic<uint32_t> queue_write{ 0 };
		DRAM_ATTR std::atomic<uint32_t> queue_read{ 0 };
		DRAM_ATTR TaskHandle_t bus_task{ nullptr };

		// Runs from RAM, so a byte gets its time also while the flash is being written.
		void IRAM_ATTR OnInterrupt(void*)
		{
			auto* const hardware = UART_LL_GET_HW(BUS_PORT);
			const auto now_us = static_cast<uint32_t>(esp_timer_get_time());

			while (0 < uart_ll_get_rxfifo_len(hardware))
			{
				uint8_t value = 0;
				uart_ll_read_rxfifo(hardware, &value, 1);

				const auto write = queue_write.load(std::memory_order_relaxed);
				if ((write - queue_read.load(std::memory_order_acquire)) < QUEUE_SIZE)
				{
					queue[write % QUEUE_SIZE] = { now_us, value };
					queue_write.store(write + 1, std::memory_order_release);
				}
			}
			uart_ll_clr_intsts_mask(hardware, UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_OVF);

			BaseType_t must_switch = pdFALSE;
			vTaskNotifyGiveFromISR(bus_task, &must_switch);
			portYIELD_FROM_ISR(must_switch);
		}

		// In a demonstration the UART has no connection to the pins of the real link, so it cannot send there.
		void ConnectPins(bool is_demonstration)
		{
			if (is_demonstration)
			{
				for (const auto& [pin, level] : { std::pair{ Pins::BUS_TRANSMIT, 1 }, std::pair{ Pins::BUS_DIRECTION, 0 } })
				{
					gpio_set_level(pin, level);
					gpio_set_direction(pin, GPIO_MODE_OUTPUT);
					esp_rom_gpio_connect_out_signal(pin, SIG_GPIO_OUT_IDX, false, false);
				}
				ESP_ERROR_CHECK(uart_set_pin(BUS_PORT, Pins::BENCH_REPLY, Pins::BENCH_REQUEST, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
			}
			else
			{
				esp_rom_gpio_connect_out_signal(Pins::BENCH_REPLY, SIG_GPIO_OUT_IDX, false, false);
				ESP_ERROR_CHECK(uart_set_pin(BUS_PORT, Pins::BUS_TRANSMIT, Pins::BUS_RECEIVE, Pins::BUS_DIRECTION, UART_PIN_NO_CHANGE));
			}
		}

		void SetUpUart()
		{
			uart_config_t config{};
			config.baud_rate = BAUD_RATE;
			config.data_bits = UART_DATA_8_BITS;
			config.parity = UART_PARITY_DISABLE;
			config.stop_bits = UART_STOP_BITS_1;
			config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
			config.source_clk = UART_SCLK_DEFAULT;
			ESP_ERROR_CHECK(uart_param_config(BUS_PORT, &config));
			ConnectPins(false);

			auto* const hardware = UART_LL_GET_HW(BUS_PORT);
			uart_ll_set_mode(hardware, UART_MODE_RS485_HALF_DUPLEX);
			uart_ll_set_rxfifo_full_thr(hardware, 1);
			uart_ll_rxfifo_rst(hardware);
			uart_ll_clr_intsts_mask(hardware, UART_LL_INTR_MASK);
			ESP_ERROR_CHECK(esp_intr_alloc(uart_periph_signal[BUS_PORT].irq, ESP_INTR_FLAG_IRAM | ESP_INTR_FLAG_LEVEL3, OnInterrupt, nullptr, nullptr));
			uart_ll_ena_intr_mask(hardware, UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_OVF);
		}

		void RunBusLoop(void*)
		{
			auto& shared = SharedState::Instance();
			static BusListener listener(&shared.Messages);
			auto source = PanelSource::AquaLink;
			uint32_t sent = 0;
			uint32_t dropped = 0;
			bool has_answered = false;
			uint64_t last_answer_ms = 0;
			LatencyStats reply_times;

			bus_task = xTaskGetCurrentTaskHandle();
			SetUpUart();
			ESP_ERROR_CHECK(esp_task_wdt_add(nullptr));

			while (true)
			{
				ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
				esp_task_wdt_reset();

				if (source != shared.Source())
				{
					source = shared.Source();
					ConnectPins(PanelSource::BenchPanel == source);
					listener = BusListener(&shared.Messages);
					has_answered = false;
				}

				if (shared.LinkResetWanted.exchange(false))
				{
					listener.ResetHealth();
					reply_times = {};
					sent = 0;
					dropped = 0;
				}

				const bool is_source = (PanelSource::UsbBridge != source);

				while (queue_read.load(std::memory_order_relaxed) != queue_write.load(std::memory_order_acquire))
				{
					const auto read = queue_read.load(std::memory_order_relaxed);
					const auto received = queue[read % QUEUE_SIZE];
					queue_read.store(read + 1, std::memory_order_release);

					const auto taken_us = NowUs();
					const auto reply = listener.OnByte(received.value, shared.Report(), is_source && shared.MayAnswer(), taken_us / 1'000);
					if (!reply)
					{
						continue;
					}

					const auto built_us = NowUs();
					const auto age_us = static_cast<uint32_t>(built_us) - received.at_us;
					if (age_us > LONGEST_GAP_US)
					{
						++dropped;
						continue;
					}
					if (age_us < SHORTEST_GAP_US)
					{
						esp_rom_delay_us(SHORTEST_GAP_US - age_us);
					}

					// The whole reply fits in the hardware buffer, so nothing can interrupt it.
					uart_ll_write_txfifo(UART_LL_GET_HW(BUS_PORT), reply->bytes.data(), reply->size);
					const auto sent_us = NowUs();
					const auto gap_us = static_cast<uint32_t>(sent_us) - received.at_us;
					++sent;
					has_answered = true;
					last_answer_ms = NowMs();
					listener.NoteSent(*reply, last_answer_ms);
					reply_times.Add(gap_us);

					Trace::Add(Trace::Zone::ReplyGap, Trace::Track::Bus, sent_us - gap_us, sent_us);
					Trace::Add(Trace::Zone::ReceiveLastByte, Trace::Track::Bus, sent_us - gap_us, taken_us);
					Trace::Add(Trace::Zone::BuildReply, Trace::Track::Bus, taken_us, built_us);
				}

				if (is_source)
				{
					const bool is_alive = listener.Device().PanelIsAlive(NowMs());
					shared.ChangeLink([&](LinkSnapshot& link)
					{
						link.source = source;
						link.panel_alive = is_alive;
						link.has_answered = has_answered;
						link.last_answer_ms = last_answer_ms;
						link.request = listener.Device().Request();
						link.health = listener.Health();
						link.reply = reply_times;
						link.replies_sent = sent;
						link.replies_dropped = dropped;
					});
				}
			}
		}
	}

	void StartBusLoop()
	{
		xTaskCreatePinnedToCore(RunBusLoop, "bus", 4'096, nullptr, BUS_PRIORITY, nullptr, SAFETY_CORE);
	}

}
// namespace HeaterBridge
