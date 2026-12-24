#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include <boost/beast/core/flat_buffer.hpp>

#include "concepts/is_c_array.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::Interfaces
{

    class IWebSocketBase
    {
    public:
        using ConnectionId = uint64_t;

        IWebSocketBase() = default;
        virtual ~IWebSocketBase() = default;

        virtual std::string_view Route() const = 0;

        // The entitlement required to complete the upgrade handshake (evaluated
        // by AuthorizeWebSocketUpgrade when --auth-mode is enabled).  Live-data
        // sockets declare equipment.view; binary in v1 (D13) so there is no
        // per-subject payload filtering behind it.
        virtual AccessRequirement RequiredAccess() const { return {}; }

        virtual std::optional<std::string> DequeueMessage(ConnectionId connId) = 0;

        virtual ConnectionId OnOpen() = 0;
        virtual void OnMessage(ConnectionId connId, const boost::beast::flat_buffer& buffer) = 0;
        virtual void OnPublish(ConnectionId connId) = 0;
        virtual void OnClose(ConnectionId connId) = 0;
        virtual void OnError(ConnectionId connId) = 0;

        // The server asks to be told when DequeueMessage() has something new to return for a
        // connection.  The callback must not call back into the handler: it runs while the
        // handler is queueing messages.
        using MessageQueuedCallback = std::function<void()>;

        void NotifyWhenQueued(ConnectionId connId, MessageQueuedCallback callback)
        {
            m_MessageQueuedCallbacks.insert_or_assign(connId, std::move(callback));
        }

        void StopNotifying(ConnectionId connId)
        {
            m_MessageQueuedCallbacks.erase(connId);
        }

    protected:
        // A handler calls this each time it queues a message for a connection.
        void MessageQueued(ConnectionId connId) const
        {
            if (const auto it = m_MessageQueuedCallbacks.find(connId); it != m_MessageQueuedCallbacks.end())
            {
                it->second();
            }
        }

    private:
        std::unordered_map<ConnectionId, MessageQueuedCallback> m_MessageQueuedCallbacks;
    };

	template<const auto& ROUTE_URL>
	requires (Concepts::CArray<decltype(ROUTE_URL)>)
    class IWebSocket : public IWebSocketBase
	{
	public:
        IWebSocket() = default;
        virtual ~IWebSocket() = default;

        std::string_view Route() const final
        {
            return ROUTE_URL;
        }
	};
}
// namespace AqualinkAutomate::Interfaces
