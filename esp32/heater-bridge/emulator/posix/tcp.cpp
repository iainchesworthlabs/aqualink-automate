#include "tcp.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace HeaterBridge
{

	namespace
	{
		class PosixConnection : public TcpConnection
		{
		public:
			explicit PosixConnection(int socket) : m_Socket(socket) {}
			~PosixConnection() override { close(m_Socket); }

			int Read(std::span<char> buffer) override
			{
				return static_cast<int>(recv(m_Socket, buffer.data(), buffer.size(), 0));
			}

			bool Write(std::string_view bytes) override
			{
				while (!bytes.empty())
				{
					const auto count = send(m_Socket, bytes.data(), bytes.size(), MSG_NOSIGNAL);
					if (0 >= count)
					{
						return false;
					}
					bytes.remove_prefix(static_cast<std::size_t>(count));
				}
				return true;
			}

		private:
			int m_Socket;
		};

		class PosixListener : public TcpListener
		{
		public:
			explicit PosixListener(int socket) : m_Socket(socket) {}
			~PosixListener() override { close(m_Socket); }

			std::unique_ptr<TcpConnection> Accept() override
			{
				const int connection = accept(m_Socket, nullptr, nullptr);
				if (0 > connection)
				{
					return nullptr;
				}
				const timeval limit{ 5, 0 };
				setsockopt(connection, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
				return std::make_unique<PosixConnection>(connection);
			}

		private:
			int m_Socket;
		};
	}

	std::unique_ptr<TcpListener> TcpListener::Open(uint16_t port)
	{
		const int listener = socket(AF_INET, SOCK_STREAM, 0);
		const int yes = 1;
		setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

		sockaddr_in address{};
		address.sin_family = AF_INET;
		address.sin_port = htons(port);
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if ((0 > listener) || (0 != bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address))) || (0 != listen(listener, 16)))
		{
			close(listener);
			return nullptr;
		}
		return std::make_unique<PosixListener>(listener);
	}

}
// namespace HeaterBridge
