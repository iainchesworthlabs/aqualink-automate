#include <chrono>
#include <cstddef>
#include <format>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include <boost/asio/buffer.hpp>
#include <boost/beast/core/buffers_range.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/http/parser.hpp>
#include <boost/beast/http/string_body.hpp>
#include <boost/system/error_code.hpp>
#include <emscripten/em_js.h>

#include "http/server/routing/routing.h"
#include "http/server/server_types.h"
#include "interfaces/iwebsocket.h"
#include "logging/logging.h"
#include "platform/emscripten/browser_bridge.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Logging;

// The bytes are copied (slice), because the WebAssembly memory is reused after the call.
EM_JS(void, SendResponseToPage, (int request_id, const char* data, int size), {
	Module["onResponse"](request_id, HEAPU8.slice(data, data + size));
});

EM_JS(void, SendSocketMessageToPage, (int socket_id, const char* data, int size), {
	Module["onSocketMessage"](socket_id, UTF8ToString(data, size));
});

namespace
{

	struct OpenSocket
	{
		Interfaces::IWebSocketBase* Handler{ nullptr };
		Interfaces::IWebSocketBase::ConnectionId Connection{ 0 };
	};

	// How long the application can keep requests waiting.
	constexpr std::chrono::milliseconds LONGEST_TURN{ 8 };

	std::function<bool()> run_ready_handler;
	std::unordered_map<int, OpenSocket> open_sockets;

	std::string Serialise(HTTP::Message&& message)
	{
		std::string bytes;
		boost::system::error_code ec;

		while (!message.is_done())
		{
			const auto buffers = message.prepare(ec);
			if (ec)
			{
				LogWarning(Channel::Web, [&ec] { return std::format("Could not serialise a response: {}", ec.message()); });
				break;
			}

			std::size_t size{ 0 };
			for (const auto buffer : boost::beast::buffers_range_ref(buffers))
			{
				bytes.append(static_cast<const char*>(buffer.data()), buffer.size());
				size += buffer.size();
			}
			message.consume(size);
		}

		return bytes;
	}

	void SendQueuedSocketMessages()
	{
		for (const auto& [socket_id, socket] : open_sockets)
		{
			while (const auto message = socket.Handler->DequeueMessage(socket.Connection))
			{
				SendSocketMessageToPage(socket_id, message->data(), static_cast<int>(message->size()));
				socket.Handler->OnPublish(socket.Connection);
			}
		}
	}

}
// unnamed namespace

namespace AqualinkAutomate::Platform::Browser
{

	void SetMainLoop(std::function<bool()> run_one)
	{
		run_ready_handler = std::move(run_one);
	}

}
// namespace AqualinkAutomate::Platform::Browser

bool AqualinkDemo_IsRunning()
{
	return static_cast<bool>(run_ready_handler);
}

bool AqualinkDemo_RunReadyHandlers()
{
	if (!run_ready_handler)
	{
		return false;
	}

	const auto end = std::chrono::steady_clock::now() + LONGEST_TURN;
	bool has_more{ true };
	while (has_more && (std::chrono::steady_clock::now() < end))
	{
		has_more = run_ready_handler();
	}

	SendQueuedSocketMessages();
	return has_more;
}

void AqualinkDemo_Request(int request_id, const char* data, int size)
{
	boost::beast::http::request_parser<boost::beast::http::string_body> parser;
	boost::system::error_code ec;

	parser.eager(true);
	parser.body_limit(HTTP::Routing::MAX_BODY_BYTES);
	parser.put(boost::asio::buffer(data, static_cast<std::size_t>(size)), ec);

	if (ec || !parser.is_done())
	{
		static constexpr std::string_view BAD_REQUEST{ "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n" };
		SendResponseToPage(request_id, BAD_REQUEST.data(), static_cast<int>(BAD_REQUEST.size()));
		return;
	}

	HTTP::Routing::HTTP_OnRequestDispatch(parser.release(), "127.0.0.1", [request_id](HTTP::Message&& message)
	{
		const auto bytes = Serialise(std::move(message));
		SendResponseToPage(request_id, bytes.data(), static_cast<int>(bytes.size()));
	});
}

bool AqualinkDemo_SocketOpen(int socket_id, const char* target)
{
	auto* handler = HTTP::Routing::WS_OnAccept(target);
	if (nullptr == handler)
	{
		return false;
	}

	open_sockets.insert_or_assign(socket_id, OpenSocket{ .Handler = handler, .Connection = handler->OnOpen() });
	return true;
}

void AqualinkDemo_SocketMessage(int socket_id, const char* data, int size)
{
	if (const auto it = open_sockets.find(socket_id); it != open_sockets.end())
	{
		boost::beast::flat_buffer buffer;
		buffer.commit(boost::asio::buffer_copy(buffer.prepare(static_cast<std::size_t>(size)), boost::asio::buffer(data, static_cast<std::size_t>(size))));
		it->second.Handler->OnMessage(it->second.Connection, buffer);
	}
}

void AqualinkDemo_SocketClose(int socket_id)
{
	if (const auto it = open_sockets.find(socket_id); it != open_sockets.end())
	{
		it->second.Handler->OnClose(it->second.Connection);
		open_sockets.erase(it);
	}
}
