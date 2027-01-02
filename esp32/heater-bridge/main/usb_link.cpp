#include "usb_link.h"

#include <array>
#include <cstdio>
#include <cstring>

#include "driver/usb_serial_jtag.h"
#include "esp_check.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bus_listener.h"
#include "control_task.h"
#include "cores.h"
#include "link_mux.h"
#include "management.h"
#include "settings_store.h"
#include "shared_state.h"
#include "trace.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr uint64_t STATE_INTERVAL_MS{ 500 };
		constexpr TickType_t WRITE_LIMIT{ pdMS_TO_TICKS(50) };

		// A panel message that waited in the cable or the PC for too long is not answered.
		constexpr uint64_t LONGEST_REPLY_US{ 10'000 };

		std::array<char, 8'192> text_buffer{};

		void Send(Channel channel, std::span<const uint8_t> payload)
		{
			const auto header = PacketHeader(channel, payload.size());
			const auto checksum = PacketChecksum(channel, payload);
			usb_serial_jtag_write_bytes(header.data(), header.size(), WRITE_LIMIT);
			for (std::size_t offset = 0; offset < payload.size();)
			{
				const auto part = payload.subspan(offset, std::min<std::size_t>(256, payload.size() - offset));
				const int written = usb_serial_jtag_write_bytes(part.data(), part.size(), WRITE_LIMIT);
				if (0 >= written)
				{
					return;	// Nobody reads on the PC. The reader there finds the next packet by itself.
				}
				offset += static_cast<std::size_t>(written);
			}
			usb_serial_jtag_write_bytes(&checksum, 1, WRITE_LIMIT);
		}

		std::span<const uint8_t> AsBytes(std::span<const char> text)
		{
			return { reinterpret_cast<const uint8_t*>(text.data()), text.size() };
		}

		void SendTrace()
		{
			Trace::Exporter exporter;
			while (const auto size = exporter.Next(std::span(text_buffer).first(2'048)))
			{
				Send(Channel::Trace, AsBytes(std::span(text_buffer).first(size)));
			}
			Send(Channel::Trace, {});
		}

		// The text for the label. Only the USB cable gives it: who holds the board may know its secrets.
		const char* Label()
		{
			static std::array<char, 96> label{};
			std::array<uint8_t, 6> mac{};
			esp_read_mac(mac.data(), ESP_MAC_WIFI_SOFTAP);
			std::snprintf(label.data(), label.size(), "network Heater-Bridge-%02X%02X, password %s, PIN %s", mac[4], mac[5], SettingsStore::SetupPassword().data(), SettingsStore::Pin().data());
			return label.data();
		}

		void RunUsbLink(void*)
		{
			auto& shared = SharedState::Instance();
			static PacketReader reader;
			static BusListener listener(&shared.Messages);
			LatencyStats reply_times;
			uint32_t sent = 0;
			uint32_t dropped = 0;
			bool has_answered = false;
			uint64_t last_answer_ms = 0;
			uint64_t last_state_ms = 0;
			bool was_source = false;

			usb_serial_jtag_driver_config_t config{};
			config.rx_buffer_size = 1'024;
			config.tx_buffer_size = 4'096;
			ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));

			while (true)
			{
				std::array<uint8_t, 64> bytes{};
				const int count = usb_serial_jtag_read_bytes(bytes.data(), bytes.size(), pdMS_TO_TICKS(20));
				const auto read_us = NowUs();
				const bool is_source = (PanelSource::UsbBridge == shared.Source());

				if (is_source && !was_source)
				{
					listener = BusListener(&shared.Messages);
					reply_times = {};
					sent = 0;
					dropped = 0;
					has_answered = false;
				}
				was_source = is_source;

				for (int i = 0; i < count; ++i)
				{
					if (!reader.Push(bytes[static_cast<std::size_t>(i)]))
					{
						continue;
					}

					switch (reader.PacketChannel())
					{
					case Channel::Bus:
						for (const auto byte : reader.Payload())
						{
							const auto reply = listener.OnByte(byte, shared.Report(), is_source && shared.MayAnswer(), NowMs());
							if (reply && ((NowUs() - read_us) > LONGEST_REPLY_US))
							{
								++dropped;
							}
							else if (reply)
							{
								Send(Channel::Bus, reply->View());
								const auto sent_us = NowUs();
								++sent;
								has_answered = true;
								last_answer_ms = NowMs();
								listener.NoteSent(*reply, last_answer_ms);
								reply_times.Add(static_cast<uint32_t>(sent_us - read_us));
								Trace::Add(Trace::Zone::UsbReply, Trace::Track::Usb, read_us, sent_us);
							}
						}
						break;

					case Channel::Command:
					{
						const auto payload = reader.Payload();
						const std::string_view command{ reinterpret_cast<const char*>(payload.data()), payload.size() };
						const char* const result = ("label" == command) ? Label() : RunCommand(command);
						Send(Channel::Command, AsBytes({ result, std::strlen(result) }));
						break;
					}

					case Channel::History:
					{
						const std::size_t size = AppCopy()->WriteHistory(text_buffer);
						Send(Channel::History, AsBytes(std::span(text_buffer).first(size)));
						break;
					}

					case Channel::TraceRequest:
						SendTrace();
						break;

					default:
						break;
					}
				}

				if (is_source)
				{
					const bool is_alive = listener.Device().PanelIsAlive(NowMs());
					shared.ChangeLink([&](LinkSnapshot& link)
					{
						link = {};
						link.source = PanelSource::UsbBridge;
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

				if (((NowMs() - last_state_ms) >= STATE_INTERVAL_MS) && usb_serial_jtag_is_connected())
				{
					last_state_ms = NowMs();
					Trace::ScopedZone zone(Trace::Zone::WriteState, Trace::Track::Usb);
					if (const auto size = WriteFullState(text_buffer))
					{
						Send(Channel::State, AsBytes(std::span(text_buffer).first(size)));
					}
				}
			}
		}
	}

	void StartUsbLink()
	{
		xTaskCreatePinnedToCore(RunUsbLink, "usb", 6'144, nullptr, USB_PRIORITY, nullptr, OTHER_CORE);
	}

}
// namespace HeaterBridge
