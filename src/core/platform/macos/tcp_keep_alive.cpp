#include <cerrno>

#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

#include "platform/tcp_keep_alive.h"

namespace AqualinkAutomate::Platform
{

	void EnableTcpKeepAlive(boost::asio::ip::tcp::socket::native_handle_type socket, boost::system::error_code& ec)
	{
		auto set_option = [socket](int level, int name, int value)
			{
				return 0 == ::setsockopt(socket, level, name, &value, sizeof(value));
			};

		// macOS names the idle time TCP_KEEPALIVE.  TCP_RXT_CONNDROPTIME covers the case
		// keep-alive does not: data that was sent but never acknowledged.
		const bool success =
			set_option(SOL_SOCKET, SO_KEEPALIVE, 1) &&
			set_option(IPPROTO_TCP, TCP_KEEPALIVE, 30) &&
			set_option(IPPROTO_TCP, TCP_KEEPINTVL, 10) &&
			set_option(IPPROTO_TCP, TCP_KEEPCNT, 3) &&
			set_option(IPPROTO_TCP, TCP_RXT_CONNDROPTIME, 60);

		ec = success ? boost::system::error_code{} : boost::system::error_code(errno, boost::system::system_category());
	}

}
// namespace AqualinkAutomate::Platform
