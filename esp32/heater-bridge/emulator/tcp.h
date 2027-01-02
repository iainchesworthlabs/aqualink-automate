#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace HeaterBridge
{

	class TcpConnection
	{
	public:
		virtual ~TcpConnection() = default;

		// Waits some seconds at most. Zero or less: the other side is gone or silent.
		virtual int Read(std::span<char> buffer) = 0;
		virtual bool Write(std::string_view bytes) = 0;
	};

	// Accepts connections from this computer only.
	class TcpListener
	{
	public:
		// Nothing when the port is in use.
		static std::unique_ptr<TcpListener> Open(uint16_t port);

		virtual ~TcpListener() = default;
		virtual std::unique_ptr<TcpConnection> Accept() = 0;
	};

}
// namespace HeaterBridge
