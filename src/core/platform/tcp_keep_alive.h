#pragma once

#include <boost/asio/ip/tcp.hpp>
#include <boost/system/error_code.hpp>

namespace AqualinkAutomate::Platform
{

	/// Probe an idle TCP connection so a peer that vanished without closing it (power loss,
	/// unplugged cable) is reported as a socket error after about one minute.
	void EnableTcpKeepAlive(boost::asio::ip::tcp::socket::native_handle_type socket, boost::system::error_code& ec);

}
// namespace AqualinkAutomate::Platform
