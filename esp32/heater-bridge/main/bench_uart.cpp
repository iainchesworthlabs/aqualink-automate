#include "bench_uart.h"

#include <atomic>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_rom_gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/uart_periph.h"

#include "pins.h"
#include "shared_state.h"
#include "trace.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr uart_port_t BENCH_PORT{ UART_NUM_0 };
		constexpr int BAUD_RATE{ 9'600 };
		constexpr uint32_t BIT_TIME_US{ 1'000'000 / BAUD_RATE };
		constexpr TickType_t POLL_INTERVAL{ pdMS_TO_TICKS(250) };
		constexpr TickType_t REPLY_LIMIT{ pdMS_TO_TICKS(50) };
		constexpr TickType_t BYTE_LIMIT{ pdMS_TO_TICKS(5) };

		// Just below the bus loop, so that its own measurement is not late either.
		constexpr UBaseType_t BENCH_PRIORITY{ 21 };

		// Times of the edges on the two lines. The tasks cannot measure the gap: the bus loop has the
		// higher priority and holds the processor while it waits to reply.
		DRAM_ATTR std::atomic<uint32_t> last_request_edge_us{ 0 };
		DRAM_ATTR std::atomic<uint32_t> first_reply_edge_us{ 0 };
		DRAM_ATTR std::atomic<bool> reply_has_started{ false };

		// Each frame ends with 0x03, so its last rising edge is the start of the last stop bit.
		void IRAM_ATTR OnRequestEdge(void*)
		{
			last_request_edge_us.store(static_cast<uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);
		}

		void IRAM_ATTR OnReplyEdge(void*)
		{
			if (!reply_has_started.load(std::memory_order_relaxed))
			{
				first_reply_edge_us.store(static_cast<uint32_t>(esp_timer_get_time()), std::memory_order_relaxed);
				reply_has_started.store(true, std::memory_order_release);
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
			ESP_ERROR_CHECK(uart_driver_install(BENCH_PORT, 256, 0, 0, nullptr, 0));
			ESP_ERROR_CHECK(uart_param_config(BENCH_PORT, &config));
			ESP_ERROR_CHECK(uart_set_rx_full_threshold(BENCH_PORT, 1));

			// Join the two UARTs on the pins, with no wire: what one sends, the other receives. A real
			// transceiver must not be connected while the bench panel is on.
			gpio_input_enable(Pins::BUS_RECEIVE);
			gpio_input_enable(Pins::BUS_TRANSMIT);
			gpio_set_direction(Pins::BUS_RECEIVE, GPIO_MODE_INPUT_OUTPUT);
			esp_rom_gpio_connect_out_signal(Pins::BUS_RECEIVE, UART_PERIPH_SIGNAL(BENCH_PORT, SOC_UART_TX_PIN_IDX), false, false);
			esp_rom_gpio_connect_in_signal(Pins::BUS_TRANSMIT, UART_PERIPH_SIGNAL(BENCH_PORT, SOC_UART_RX_PIN_IDX), false);

			ESP_ERROR_CHECK(gpio_install_isr_service(ESP_INTR_FLAG_IRAM));
			ESP_ERROR_CHECK(gpio_set_intr_type(Pins::BUS_RECEIVE, GPIO_INTR_POSEDGE));
			ESP_ERROR_CHECK(gpio_set_intr_type(Pins::BUS_TRANSMIT, GPIO_INTR_NEGEDGE));
			ESP_ERROR_CHECK(gpio_isr_handler_add(Pins::BUS_RECEIVE, OnRequestEdge, nullptr));
			ESP_ERROR_CHECK(gpio_isr_handler_add(Pins::BUS_TRANSMIT, OnReplyEdge, nullptr));
		}

		void RunBenchPanel(void*)
		{
			auto& shared = SharedState::Instance();
			LatencyStats wire_times;
			uint32_t no_reply = 0;
			uint32_t resets_seen = 0;

			// The bus loop sets up the pins first.
			vTaskDelay(pdMS_TO_TICKS(100));
			SetUpUart();

			auto wake = xTaskGetTickCount();
			while (true)
			{
				vTaskDelayUntil(&wake, POLL_INTERVAL);
				if (PanelSource::BenchPanel != shared.Source())
				{
					continue;
				}

				if (const uint32_t resets = shared.LinkResets; resets_seen != resets)
				{
					resets_seen = resets;
					wire_times = {};
					no_reply = 0;
				}

				WireBytes request;
				{
					LockedApp app;
					if (!app->BenchCableIsConnected())
					{
						continue;
					}
					request = EncodeFrame(JxiDevice::ADDRESS, app->Bench().Request());
				}

				// The board may start to answer while this request is on its way.
				const bool expects_reply = shared.MayAnswer();
				const auto started_us = NowUs();
				uart_flush_input(BENCH_PORT);
				reply_has_started = false;
				uart_write_bytes(BENCH_PORT, request.bytes.data(), request.size);
				uart_wait_tx_done(BENCH_PORT, portMAX_DELAY);

				JandyFrameDecoder decoder;
				bool is_complete = false;
				uint8_t byte = 0;
				bool is_first = true;
				while (!is_complete && (1 == uart_read_bytes(BENCH_PORT, &byte, 1, is_first ? REPLY_LIMIT : BYTE_LIMIT)))
				{
					if (is_first)
					{
						is_first = false;
						const auto gap_us = static_cast<int32_t>(first_reply_edge_us - last_request_edge_us - BIT_TIME_US);
						wire_times.Add(static_cast<uint32_t>(std::max<int32_t>(gap_us, 0)));
					}
					is_complete = decoder.Push(byte);
				}
				Trace::Add(Trace::Zone::BenchExchange, Trace::Track::Bench, started_us, NowUs());

				if (is_complete)
				{
					LockedApp app;
					app->Bench().OnReply(decoder.Frame(), app->AppMs());
				}
				else if (expects_reply)
				{
					++no_reply;
				}

				shared.ChangeLink([&](LinkSnapshot& link)
				{
					link.wire = wire_times;
					link.bench_no_reply = no_reply;
				});
			}
		}
	}

	void StartBenchPanel()
	{
		xTaskCreate(RunBenchPanel, "bench", 4'096, nullptr, BENCH_PRIORITY, nullptr);
	}

}
// namespace HeaterBridge
