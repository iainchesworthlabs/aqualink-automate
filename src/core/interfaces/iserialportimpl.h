#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include <boost/asio/buffer.hpp>
#include <boost/asio/error.hpp>
#include <boost/system/error_code.hpp>

#include "serial/serial_port_enums.h"

namespace AqualinkAutomate::Interfaces
{

    class ISerialPortImpl
    {
    public:
        ISerialPortImpl() = default;
        virtual ~ISerialPortImpl() = default;

        ISerialPortImpl(const ISerialPortImpl&) = delete;
        ISerialPortImpl& operator=(const ISerialPortImpl&) = delete;
        ISerialPortImpl(ISerialPortImpl&& other) noexcept = delete;
        ISerialPortImpl& operator=(ISerialPortImpl&& other) = delete;

        virtual void open(const std::string& device) = 0;
        virtual void open(const std::string& device, boost::system::error_code& ec) = 0;

        // Open the device without blocking the calling thread for longer than a local
        // device open takes.  The default suits local devices: it opens synchronously and
        // calls the handler before returning.  Transports whose open can wait on a remote
        // host override it and call the handler later, from the executor.  The handler is
        // not called if the port is closed or destroyed first.
        using OpenHandler = std::function<void(const boost::system::error_code&)>;
        virtual void async_open(const std::string& device, OpenHandler handler)
        {
            boost::system::error_code ec;
            open(device, ec);
            handler(ec);
        }

        virtual bool is_open() const = 0;
        virtual void cancel() = 0;
        virtual void cancel(boost::system::error_code& ec) = 0;
        virtual void close() = 0;
        virtual void close(boost::system::error_code& ec) = 0;

        virtual void set_baud_rate(uint32_t rate, boost::system::error_code& ec) = 0;
        virtual void set_character_size(uint8_t bits, boost::system::error_code& ec) = 0;
        virtual void set_flow_control(Serial::FlowControl fc, boost::system::error_code& ec) = 0;
        virtual void set_parity(Serial::Parity p, boost::system::error_code& ec) = 0;
        virtual void set_stop_bits(Serial::StopBits sb, boost::system::error_code& ec) = 0;
        virtual void set_read_timeout(std::chrono::milliseconds timeout, boost::system::error_code& ec) = 0;

        virtual std::size_t read_some(const boost::asio::mutable_buffer& b) = 0;
        virtual std::size_t read_some(const boost::asio::mutable_buffer& b, boost::system::error_code& ec) = 0;

        // Wait, without blocking the calling thread, until data arrives or the port fails,
        // then call the handler from the executor.  Zero bytes without an error means that
        // nothing usable arrived: read again.  A port that fails closes itself first, as it
        // does in read_some().  The buffer must stay valid until the handler has run or the
        // execution context is destroyed.  The handler is not called if the port is
        // destroyed first.  Only one read may be waiting at a time.  The default is for
        // ports that have nothing to wait for, such as a capture file: it reports
        // operation_not_supported before it returns.
        using ReadHandler = std::function<void(const boost::system::error_code&, std::size_t)>;
        virtual void async_read_some(const boost::asio::mutable_buffer&, ReadHandler handler)
        {
            handler(boost::asio::error::operation_not_supported, 0);
        }

        virtual std::size_t write_some(const boost::asio::const_buffer& b) = 0;
        virtual std::size_t write_some(const boost::asio::const_buffer& b, boost::system::error_code& ec) = 0;

    };

}
// namespace AqualinkAutomate::Interfaces
