#include <chrono>
#include <cstdio>

#include <poll.h>
#include <unistd.h>

#include "link_mux.h"
#include "virtual_board.h"

using namespace HeaterBridge;

namespace
{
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
		static const auto start = std::chrono::steady_clock::now();
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
	}

	void OnPacket(VirtualBoard& board, const PacketReader& reader)
	{
		const auto payload = reader.Payload();
		switch (reader.PacketChannel())
		{
		case Channel::Command:
			SendText(Channel::Command, board.Command({ reinterpret_cast<const char*>(payload.data()), payload.size() }));
			break;
		case Channel::History:
			SendText(Channel::History, board.History());
			break;
		case Channel::TraceRequest:
			SendText(Channel::Trace, "{\"traceEvents\":[]}");
			SendText(Channel::Trace, "");
			break;
		case Channel::Bus:
			for (const auto byte : payload)
			{
				board.OnPanelByte(byte, NowMs(), [](std::span<const uint8_t> reply) { Send(Channel::Bus, reply); return true; });
			}
			break;
		default:
			break;
		}
	}
}

int main()
{
	constexpr uint64_t STATE_INTERVAL_MS{ 500 };

	static VirtualBoard board(PanelSource::BenchPanel, "simulator", "");
	PacketReader reader;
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
				if (reader.Push(byte))
				{
					OnPacket(board, reader);
				}
			}
		}

		const auto now_ms = NowMs();
		board.Update(now_ms);
		if ((now_ms - last_state_ms) >= STATE_INTERVAL_MS)
		{
			last_state_ms = now_ms;
			SendText(Channel::State, board.State(now_ms));
		}
	}
}
