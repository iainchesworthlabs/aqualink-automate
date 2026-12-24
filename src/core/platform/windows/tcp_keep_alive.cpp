#include <WinSock2.h>
#include <MSTcpIP.h>

#include "platform/tcp_keep_alive.h"

namespace AqualinkAutomate::Platform
{

	void EnableTcpKeepAlive(boost::asio::ip::tcp::socket::native_handle_type socket, boost::system::error_code& ec)
	{
		// Windows fixes the probe count at 10, so a 3 s interval gives up 30 s after the
		// first probe.
		tcp_keepalive settings{};
		settings.onoff = 1;
		settings.keepalivetime = 30000;
		settings.keepaliveinterval = 3000;

		DWORD bytes_returned = 0;
		if (SOCKET_ERROR == ::WSAIoctl(socket, SIO_KEEPALIVE_VALS, &settings, sizeof(settings), nullptr, 0, &bytes_returned, nullptr, nullptr))
		{
			ec = boost::system::error_code(::WSAGetLastError(), boost::system::system_category());
		}
		else
		{
			ec = {};
		}
	}

}
// namespace AqualinkAutomate::Platform
