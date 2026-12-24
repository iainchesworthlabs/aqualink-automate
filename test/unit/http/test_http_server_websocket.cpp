#include <chrono>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core/buffers_to_string.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/core/tcp_stream.hpp>
#include <boost/beast/websocket/stream.hpp>
#include <boost/test/unit_test.hpp>

#include "auth/entitlement.h"
#include "auth/entitlement_vocabulary.h"
#include "auth/subject.h"
#include "http/server/http_server.h"
#include "http/server/routing/routing.h"
#include "interfaces/iwebsocket.h"

using namespace AqualinkAutomate;

//=============================================================================
// Live WebSocket connections on HttpServer, with a real client over loopback.
// The client and the server share one io_context that the test runs.
//=============================================================================

inline constexpr char HSW_ROUTE_URL[] = "/hsw/ws";

namespace
{
	class QueueWebSocket final : public Interfaces::IWebSocket<HSW_ROUTE_URL>
	{
	public:
		Interfaces::AccessRequirement RequiredAccess() const override
		{
			return { .Action = Auth::Vocabulary::EQUIPMENT_VIEW };
		}

		void Queue(std::string message)
		{
			m_Messages.push_back(std::move(message));
			MessageQueued(1);
		}

		std::optional<std::string> DequeueMessage(ConnectionId) override
		{
			if (m_Messages.empty())
			{
				return std::nullopt;
			}
			auto message = std::move(m_Messages.front());
			m_Messages.pop_front();
			return message;
		}

		ConnectionId OnOpen() override { ++OpenCount; return 1; }
		void OnMessage(ConnectionId, const boost::beast::flat_buffer&) override {}
		void OnPublish(ConnectionId) override {}
		void OnClose(ConnectionId) override { ++CloseCount; }
		void OnError(ConnectionId) override {}

		int OpenCount{ 0 };
		int CloseCount{ 0 };

	private:
		std::deque<std::string> m_Messages;
	};

	struct WebSocketFixture
	{
		WebSocketFixture()
			: Client(Ioc)
		{
			HTTP::Routing::Clear();

			auto handler = std::make_unique<QueueWebSocket>();
			Handler = handler.get();
			HTTP::Routing::Add(std::move(handler));

			// Take a free port, so that the server can bind a known one.
			boost::asio::ip::tcp::acceptor probe(Ioc, { boost::asio::ip::make_address("127.0.0.1"), 0 });
			Endpoint = probe.local_endpoint();
		}

		~WebSocketFixture()
		{
			HTTP::Routing::Clear();
		}

		template<typename PRED>
		bool RunUntil(PRED pred, std::chrono::milliseconds budget = std::chrono::seconds(3))
		{
			const auto deadline = std::chrono::steady_clock::now() + budget;
			while (!pred() && (std::chrono::steady_clock::now() < deadline))
			{
				Ioc.run_one_for(std::chrono::milliseconds(5));
			}
			return pred();
		}

		void Connect()
		{
			bool done = false;
			boost::system::error_code result;
			Client.next_layer().connect(Endpoint);
			Client.async_handshake("127.0.0.1", HSW_ROUTE_URL, [&](boost::system::error_code ec) { result = ec; done = true; });
			BOOST_REQUIRE(RunUntil([&] { return done; }));
			BOOST_REQUIRE_MESSAGE(!result, result.message());
			BOOST_REQUIRE(RunUntil([&] { return Handler->OpenCount == 1; }));
		}

		std::string Read()
		{
			bool done = false;
			boost::system::error_code result;
			boost::beast::flat_buffer buffer;
			Client.async_read(buffer, [&](boost::system::error_code ec, std::size_t) { result = ec; done = true; });
			BOOST_REQUIRE(RunUntil([&] { return done; }));
			BOOST_REQUIRE_MESSAGE(!result, result.message());
			return boost::beast::buffers_to_string(buffer.data());
		}

		boost::asio::io_context Ioc;
		boost::asio::ip::tcp::endpoint Endpoint;
		boost::beast::websocket::stream<boost::asio::ip::tcp::socket> Client;
		QueueWebSocket* Handler{ nullptr };
	};

	Auth::Subject MakeSubject(bool entitled)
	{
		Auth::Subject subject;
		subject.Authenticated = entitled;
		if (entitled)
		{
			subject.Entitlements = Auth::EntitlementSet::Parse({ "equipment.view" });
		}
		return subject;
	}
}
// anonymous namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpServerWebSocket, WebSocketFixture)

BOOST_AUTO_TEST_CASE(QueuedMessages_AreSentInOrder)
{
	HTTP::HttpServer server(Ioc, Endpoint);
	BOOST_REQUIRE(server.Start());

	// Queued before the connection opens: sent as soon as it does.
	Handler->Queue("first");
	Connect();
	BOOST_CHECK_EQUAL(Read(), "first");

	Handler->Queue("second");
	Handler->Queue("third");
	BOOST_CHECK_EQUAL(Read(), "second");
	BOOST_CHECK_EQUAL(Read(), "third");

	server.Stop();

	// The server has gone, so there is no connection to notify.
	Handler->Queue("fourth");
}

// Regression: the check used to run every 500 passes of the main loop, so its interval
// depended on how busy the application was.
BOOST_AUTO_TEST_CASE(CheckCredentials_ClosesOnlyRevokedConnections)
{
	bool entitled = true;
	HTTP::Routing::SetSubjectResolver([&entitled](const HTTP::Request&, bool) { return MakeSubject(entitled); });

	HTTP::Routing::SecurityConfig config;
	config.AuthModeEnabled = true;
	HTTP::HttpServer server(Ioc, Endpoint, std::nullopt, config);
	BOOST_REQUIRE(server.Start());
	Connect();

	bool client_closed = false;
	boost::beast::flat_buffer buffer;
	Client.async_read(buffer, [&](boost::system::error_code ec, std::size_t) { client_closed = static_cast<bool>(ec); });

	server.CheckCredentials();
	BOOST_CHECK_EQUAL(Handler->CloseCount, 0);

	entitled = false;
	server.CheckCredentials();
	BOOST_CHECK_EQUAL(Handler->CloseCount, 1);
	BOOST_CHECK(RunUntil([&] { return client_closed; }));

	server.Stop();
}

BOOST_AUTO_TEST_SUITE_END()
