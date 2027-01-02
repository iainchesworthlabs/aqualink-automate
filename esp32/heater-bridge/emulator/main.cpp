#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "serial_port.h"
#include "tcp.h"
#include "virtual_board.h"
#include "web_server.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr const char* HELP{ R"(Heater bridge emulator. It answers as a Jandy JXi heater, with simulated heaters behind it.

  heater-bridge-emulator [--port COM5] [--web-port 8090] [--settings FILE]

  --port      The serial port on which a panel emulator asks. Without it, a small panel in the
              program asks.
  --web-port  The port of the web page, for this computer only. 8090 at first.
  --settings  Keeps the settings in this file.

NEVER give it the port of a real pool. It only listens at first. Start to answer on the page, under
Pool panel.
)" };

		struct Options
		{
			std::string port{};
			std::string settings{};
			uint16_t web_port{ 8'090 };
			bool is_valid{ true };
		};

		Options ReadOptions(int count, char** values)
		{
			Options options;
			for (int i = 1; i < count; i += 2)
			{
				const std::string name = values[i];
				const std::string value = ((i + 1) < count) ? values[i + 1] : "";
				if (value.empty())
				{
					options.is_valid = false;
				}
				else if ("--port" == name)
				{
					options.port = value;
				}
				else if ("--settings" == name)
				{
					options.settings = value;
				}
				else if ("--web-port" == name)
				{
					const auto parsed = std::from_chars(value.data(), value.data() + value.size(), options.web_port);
					options.is_valid = options.is_valid && (std::errc{} == parsed.ec) && (0 != options.web_port);
				}
				else
				{
					options.is_valid = false;
				}
			}

			// A name such as host:port would be a network link, and that could be the one of a pool.
			const bool is_plain = std::all_of(options.port.begin(), options.port.end(), [](char letter) { return (':' != letter) && ('\\' != letter); });
			options.is_valid = options.is_valid && is_plain;
			return options;
		}

		void LoadSettings(VirtualBoard& board, const std::string& path)
		{
			std::ifstream file(path);
			for (std::string line; std::getline(file, line);)
			{
				line.erase(std::find(line.begin(), line.end(), '\r'), line.end());
				if (const std::string result = board.Command(line); "ok" != result)
				{
					std::printf("The setting \"%s\" was not used: %s.\n", line.c_str(), result.c_str());
				}
			}
			board.App().TakeSettingsChanged();
		}

		// A message that came together with the start of the next one is old. Its reply would be late.
		void ServePort(SerialPort& port, VirtualBoard& board, std::mutex& lock)
		{
			constexpr auto LONGEST_GAP = std::chrono::milliseconds(10);

			std::array<uint8_t, 256> bytes{};
			while (true)
			{
				const int count = port.Read(bytes);
				const auto received_at = std::chrono::steady_clock::now();
				if (0 > count)
				{
					std::printf("The serial port is gone. Start the program again when it is back.\n");
					return;
				}

				const std::scoped_lock guard(lock);
				for (int i = 0; i < count; ++i)
				{
					const bool is_last = ((count - 1) == i);
					board.OnPanelByte(bytes[static_cast<std::size_t>(i)], NowMs(), [&](std::span<const uint8_t> reply)
					{
						return is_last && ((std::chrono::steady_clock::now() - received_at) < LONGEST_GAP) && port.Write(reply);
					});
				}
			}
		}

		int Run(const Options& options)
		{
			std::unique_ptr<SerialPort> port;
			if (!options.port.empty())
			{
				port = SerialPort::Open(options.port);
				if (!port)
				{
					std::printf("The port %s cannot be opened. Does another program use it?\n", options.port.c_str());
					return 1;
				}
			}

			const auto listener = TcpListener::Open(options.web_port);
			if (!listener)
			{
				std::printf("Port %u is in use. Give another one with --web-port.\n", static_cast<unsigned>(options.web_port));
				return 1;
			}

			static std::mutex lock;
			static VirtualBoard board(port ? PanelSource::AquaLink : PanelSource::BenchPanel, port ? "serial" : "simulator", options.port);
			if (!options.settings.empty())
			{
				LoadSettings(board, options.settings);
			}

			std::thread([&] { RunWebServer(*listener, board, lock); }).detach();
			if (port)
			{
				std::thread([&] { ServePort(*port, board, lock); }).detach();
			}

			std::printf("Heater bridge emulator %s\nWeb page: http://127.0.0.1:%u\n%s%s\nCtrl+C stops it.\n", HEATER_BRIDGE_VERSION, static_cast<unsigned>(options.web_port),
				port ? "It listens on " : "The small panel in the program asks. Start it on the page, under Demo.", options.port.c_str());
			std::fflush(stdout);

			while (true)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(SafetyGuard::CHECK_INTERVAL_MS));
				std::string to_save;
				{
					const std::scoped_lock guard(lock);
					board.Update(NowMs());
					if (board.App().TakeSettingsChanged() && !options.settings.empty())
					{
						to_save = board.Settings();
					}
				}
				if (!to_save.empty())
				{
					std::ofstream(options.settings, std::ios::trunc) << to_save;
				}
			}
		}
	}

	uint64_t NowMs()
	{
		static const auto start = std::chrono::steady_clock::now();
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
	}

}
// namespace HeaterBridge

int main(int count, char** values)
{
	const auto options = HeaterBridge::ReadOptions(count, values);
	if (!options.is_valid)
	{
		std::printf("%s", HeaterBridge::HELP);
		return 2;
	}
	return HeaterBridge::Run(options);
}
