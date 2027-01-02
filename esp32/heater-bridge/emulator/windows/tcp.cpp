#include "tcp.h"

#include <winsock2.h>
#include <ws2tcpip.h>

namespace HeaterBridge
{

	namespace
	{
		class WindowsConnection : public TcpConnection
		{
		public:
			explicit WindowsConnection(SOCKET socket) : m_Socket(socket) {}
			~WindowsConnection() override
			{
				// Without this the last bytes of an answer can get lost.
				shutdown(m_Socket, SD_SEND);
				closesocket(m_Socket);
			}

			int Read(std::span<char> buffer) override
			{
				return recv(m_Socket, buffer.data(), static_cast<int>(buffer.size()), 0);
			}

			bool Write(std::string_view bytes) override
			{
				while (!bytes.empty())
				{
					const int count = send(m_Socket, bytes.data(), static_cast<int>(bytes.size()), 0);
					if (0 >= count)
					{
						return false;
					}
					bytes.remove_prefix(static_cast<std::size_t>(count));
				}
				return true;
			}

		private:
			SOCKET m_Socket;
		};

		class WindowsListener : public TcpListener
		{
		public:
			explicit WindowsListener(SOCKET socket) : m_Socket(socket) {}
			~WindowsListener() override { closesocket(m_Socket); }

			std::unique_ptr<TcpConnection> Accept() override
			{
				const SOCKET connection = accept(m_Socket, nullptr, nullptr);
				if (INVALID_SOCKET == connection)
				{
					return nullptr;
				}
				const DWORD limit_ms = 5'000;
				setsockopt(connection, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&limit_ms), sizeof(limit_ms));
				return std::make_unique<WindowsConnection>(connection);
			}

		private:
			SOCKET m_Socket;
		};
	}

	std::unique_ptr<TcpListener> TcpListener::Open(uint16_t port)
	{
		WSADATA data{};
		if (0 != WSAStartup(MAKEWORD(2, 2), &data))
		{
			return nullptr;
		}

		const SOCKET listener = socket(AF_INET, SOCK_STREAM, 0);
		const BOOL yes = TRUE;
		setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&yes), sizeof(yes));

		sockaddr_in address{};
		address.sin_family = AF_INET;
		address.sin_port = htons(port);
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if ((INVALID_SOCKET == listener) || (0 != bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address))) || (0 != listen(listener, 16)))
		{
			closesocket(listener);
			return nullptr;
		}
		return std::make_unique<WindowsListener>(listener);
	}

}
// namespace HeaterBridge
