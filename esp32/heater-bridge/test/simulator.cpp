#include <chrono>
#include <cstdio>
#include <string>

#include <poll.h>
#include <unistd.h>

#include "bridge_app.h"
#include "link_mux.h"

using namespace HeaterBridge;

namespace
{
	std::array<char, 8'192> buffer{};

	void Send(Channel channel, std::span<const uint8_t> payload)
	{
		const auto header = PacketHeader(channel, payload.size());
		const auto checksum = PacketChecksum(channel, payload);
		std::fwrite(header.data(), 1, header.size(), stdout);
		std::fwrite(payload.data(), 1, payload.size(), stdout);
		std::fwrite(&checksum, 1, 1, stdout);
		std::fflush(stdout);
	}

	void SendText(Channel channel, std::string_view text)
	{
		Send(channel, { reinterpret_cast<const uint8_t*>(text.data()), text.size() });
	}

	uint64_t NowMs()
	{
		const auto now = std::chrono::steady_clock::now().time_since_epoch();
		static const auto start = now;
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count());
	}
}

int main()
{
	BridgeApp app({});
	BusListener listener;
	PacketReader reader;
	LinkSnapshot link;
	auto source = PanelSource::BenchPanel;
	uint64_t last_poll_ms = 0;
	uint64_t last_state_ms = 0;

	while (true)
	{
		pollfd input{ STDIN_FILENO, POLLIN, 0 };
		if (0 < poll(&input, 1, 10))
		{
			std::array<uint8_t, 256> bytes{};
			const auto count = read(STDIN_FILENO, bytes.data(), bytes.size());
			if (0 >= count)
			{
				return 0;
			}
			for (const auto byte : std::span(bytes).first(static_cast<std::size_t>(count)))
			{
				if (!reader.Push(byte))
				{
					continue;
				}
				const auto payload = reader.Payload();
				switch (reader.PacketChannel())
				{
				case Channel::Command:
				{
					const std::string text(payload.begin(), payload.end());
					SendText(Channel::Command, text.starts_with("stress ") ? "ok" : app.Command(text));
					break;
				}
				case Channel::History:
					SendText(Channel::History, { buffer.data(), app.WriteHistory(buffer) });
					break;
				case Channel::TraceRequest:
					SendText(Channel::Trace, "{\"traceEvents\":[]}");
					SendText(Channel::Trace, "");
					break;
				case Channel::Bus:
					for (const auto bus_byte : payload)
					{
						const bool may_answer = app.Settings().may_answer && (PanelSource::UsbBridge == app.Source());
						if (const auto reply = listener.OnByte(bus_byte, app.Outputs().report, may_answer, NowMs()))
						{
							++link.replies_sent;
							link.has_answered = true;
							link.last_answer_ms = NowMs();
							Send(Channel::Bus, reply->View());
						}
					}
					break;
				default:
					break;
				}
			}
		}

		if (app.TakeLinkReset() || (source != app.Source()))
		{
			source = app.Source();
			listener = {};
			link = {};
		}

		const auto now_ms = NowMs();
		if ((PanelSource::BenchPanel == source) && app.BenchCableIsConnected() && ((now_ms - last_poll_ms) >= 250))
		{
			last_poll_ms = now_ms;
			const auto request = EncodeFrame(JxiDevice::ADDRESS, app.Bench().Request());
			for (const auto byte : request.View())
			{
				if (const auto reply = listener.OnByte(byte, app.Outputs().report, app.Settings().may_answer, now_ms))
				{
					++link.replies_sent;
					link.has_answered = true;
					link.last_answer_ms = now_ms;
					JandyFrameDecoder decoder;
					for (const auto reply_byte : reply->View())
					{
						if (decoder.Push(reply_byte))
						{
							app.Bench().OnReply(decoder.Frame(), app.AppMs());
						}
					}
				}
			}
		}

		link.panel_alive = listener.Device().PanelIsAlive(now_ms);
		link.request = listener.Device().Request();
		link.health = listener.Health();
		app.Update(now_ms, link);

		if ((now_ms - last_state_ms) >= 500)
		{
			last_state_ms = now_ms;
			constexpr std::size_t PREFIX{ 7 };
			std::snprintf(buffer.data(), buffer.size(), "{\"app\":");
			auto size = PREFIX + app.WriteState(std::span(buffer).subspan(PREFIX));
			size += static_cast<std::size_t>(std::snprintf(buffer.data() + size, buffer.size() - size,
				",\"board\":{\"up_s\":%lu,\"idle_percent\":0,\"free_heap\":0,\"lowest_heap\":0,\"stress\":false,\"last_reset\":0,\"network\":{\"mode\":\"simulator\",\"address\":\"\"}}}",
				static_cast<unsigned long>(now_ms / 1'000)));
			SendText(Channel::State, { buffer.data(), size });
		}
	}
}
