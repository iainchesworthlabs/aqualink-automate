#include "platform/tcp_keep_alive.h"

namespace AqualinkAutomate::Platform
{

	// A page cannot open TCP sockets.
	void EnableTcpKeepAlive(boost::asio::ip::tcp::socket::native_handle_type /* socket */, boost::system::error_code& ec)
	{
		ec = boost::asio::error::operation_not_supported;
	}

}
// namespace AqualinkAutomate::Platform
