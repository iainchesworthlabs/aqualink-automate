#include "web_server.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <memory>
#include <string>
#include <thread>

// Made by CMake from the files of the web page.
extern const unsigned char PAGE[];
extern const unsigned long PAGE_SIZE;
extern const unsigned char FONT[];
extern const unsigned long FONT_SIZE;

namespace HeaterBridge
{

	namespace
	{
		constexpr std::size_t LONGEST_REQUEST{ 16'384 };
		constexpr std::size_t LONGEST_COMMAND{ 159 };
		constexpr const char* JSON{ "application/json" };
		constexpr const char* TEXT{ "text/plain" };

		struct Request
		{
			std::string method{};
			std::string path{};
			std::string query{};
			std::string headers{};		// Lower case.
			std::string body{};
		};

		std::string Header(const Request& request, const std::string& name)
		{
			const auto start = request.headers.find("\r\n" + name + ":");
			if (std::string::npos == start)
			{
				return {};
			}
			const auto value = start + name.size() + 3;
			auto text = request.headers.substr(value, request.headers.find("\r\n", value) - value);
			text.erase(0, text.find_first_not_of(' '));
			return text;
		}

		std::size_t ToNumber(std::string_view text)
		{
			std::size_t number = 0;
			std::from_chars(text.data(), text.data() + text.size(), number);
			return number;
		}

		bool ReadRequest(TcpConnection& connection, Request& request)
		{
			std::string received;
			std::array<char, 2'048> part{};
			auto head_end = std::string::npos;
			while (std::string::npos == (head_end = received.find("\r\n\r\n")))
			{
				const int count = connection.Read(part);
				if ((0 >= count) || (LONGEST_REQUEST < received.size()))
				{
					return false;
				}
				received.append(part.data(), static_cast<std::size_t>(count));
			}

			const auto line_end = received.find("\r\n");
			const auto line = received.substr(0, line_end);
			const auto first = line.find(' ');
			const auto second = line.find(' ', first + 1);
			if ((std::string::npos == first) || (std::string::npos == second))
			{
				return false;
			}
			request.method = line.substr(0, first);
			request.path = line.substr(first + 1, second - first - 1);
			if (const auto mark = request.path.find('?'); std::string::npos != mark)
			{
				request.query = request.path.substr(mark + 1);
				request.path.resize(mark);
			}
			request.headers = received.substr(line_end, head_end + 2 - line_end);
			std::transform(request.headers.begin(), request.headers.end(), request.headers.begin(), [](char letter) { return (('A' <= letter) && ('Z' >= letter)) ? static_cast<char>(letter + ('a' - 'A')) : letter; });

			request.body = received.substr(head_end + 4);
			const auto length = ToNumber(Header(request, "content-length"));
			if (LONGEST_REQUEST < length)
			{
				return false;
			}
			while (request.body.size() < length)
			{
				const int count = connection.Read(part);
				if (0 >= count)
				{
					return false;
				}
				request.body.append(part.data(), static_cast<std::size_t>(count));
			}
			return true;
		}

		void Reply(TcpConnection& connection, const char* status, const char* type, std::string_view body)
		{
			const auto head = std::string("HTTP/1.1 ") + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string(body.size())
				+ "\r\nCache-Control: no-store\r\nX-Frame-Options: DENY\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n";
			if (connection.Write(head))
			{
				connection.Write(body);
			}
		}

		void Answer(TcpConnection& connection, const Request& request, VirtualBoard& board, std::mutex& lock)
		{
			// A page of another site cannot use this server under a name of its own.
			const auto host = Header(request, "host");
			const auto name = host.substr(0, host.find(':'));
			if (("127.0.0.1" != name) && ("localhost" != name))
			{
				return Reply(connection, "403 Forbidden", TEXT, "only from this computer");
			}

			// The text is copied, so that a slow reader does not hold up the board.
			const auto text_of = [&](auto&& get)
			{
				const std::scoped_lock guard(lock);
				return std::string(get());
			};

			if ("POST" == request.method)
			{
				// The own header also stops a page of another site from sending a command.
				if (std::string::npos == request.headers.find("\r\nx-pin:"))
				{
					return Reply(connection, "403 Forbidden", TEXT, "the PIN is missing");
				}
				if ("/api/update" == request.path)
				{
					return Reply(connection, "400 Bad Request", TEXT, "only a real board can do this");
				}
				if (("/api/command" != request.path) || (LONGEST_COMMAND < request.body.size()))
				{
					return Reply(connection, "400 Bad Request", TEXT, "too long");
				}
				const auto result = text_of([&] { return board.Command(request.body); });
				return Reply(connection, ("ok" == result) ? "200 OK" : "400 Bad Request", TEXT, result);
			}

			if ("/" == request.path)
			{
				return Reply(connection, "200 OK", "text/html; charset=utf-8", { reinterpret_cast<const char*>(PAGE), PAGE_SIZE });
			}
			if ("/font.woff2" == request.path)
			{
				return Reply(connection, "200 OK", "font/woff2", { reinterpret_cast<const char*>(FONT), FONT_SIZE });
			}
			if ("/api/state" == request.path)
			{
				return Reply(connection, "200 OK", JSON, text_of([&] { return board.State(NowMs()); }));
			}
			if ("/api/history" == request.path)
			{
				return Reply(connection, "200 OK", JSON, text_of([&] { return board.History(); }));
			}
			if ("/api/settings" == request.path)
			{
				return Reply(connection, "200 OK", TEXT, text_of([&] { return board.Settings(); }));
			}
			if ("/api/bus" == request.path)
			{
				const auto after = request.query.starts_with("after=") ? ToNumber(std::string_view(request.query).substr(6)) : 0;
				return Reply(connection, "200 OK", JSON, text_of([&] { return board.Messages(static_cast<uint32_t>(after), NowMs()); }));
			}
			if ("/api/trace" == request.path)
			{
				return Reply(connection, "200 OK", JSON, "{\"traceEvents\":[]}");
			}
			Reply(connection, "404 Not Found", TEXT, "not found");
		}
	}

	void RunWebServer(TcpListener& listener, VirtualBoard& board, std::mutex& lock)
	{
		while (true)
		{
			// A browser opens connections that it does not use at once, so each one has its own thread.
			std::shared_ptr<TcpConnection> connection = listener.Accept();
			if (!connection)
			{
				continue;
			}
			std::thread([connection, &board, &lock]
			{
				Request request;
				if (ReadRequest(*connection, request))
				{
					Answer(*connection, request, board, lock);
				}
			}).detach();
		}
	}

}
// namespace HeaterBridge
