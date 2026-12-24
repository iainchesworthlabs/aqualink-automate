#include <memory>
#include <string>

#include <boost/test/unit_test.hpp>

#include <boost/beast/http/verb.hpp>
#include <boost/beast/http/status.hpp>
#include <boost/beast/http/field.hpp>

#include <nlohmann/json.hpp>

#include "http/server/server_types.h"
#include "http/webroute_command_helpers.h"
#include "http/webroute_equipment_command.h"
#include "http/websocket_equipment.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/command_tracker.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;

namespace
{
	struct CommandOutcomeFixture : public Test::HubLocatorInjector
	{
		CommandOutcomeFixture()
		{
			Register(tracker);
		}

		HTTP::Response Send(boost::beast::http::verb verb, const std::string& id)
		{
			HTTP::WebRoute_Equipment_Command route(*this);

			HTTP::Request req;
			req.version(11);
			req.method(verb);
			req.target("/api/equipment/commands/" + id);
			req.set(boost::beast::http::field::host, "localhost.localdomain");
			req.prepare_payload();

			return route.OnRequest(req);
		}

		std::shared_ptr<Kernel::CommandTracker> tracker{ std::make_shared<Kernel::CommandTracker>() };
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpRoutes_CommandOutcome, CommandOutcomeFixture)

BOOST_AUTO_TEST_CASE(Get_FollowsACommandFromQueuedToItsFinalState)
{
	const auto id = tracker->Track({ .description = "toggle 'Pool Light'" });

	auto queued = nlohmann::json::parse(Send(boost::beast::http::verb::get, id).body());
	BOOST_CHECK_EQUAL(id, queued["command_id"].get<std::string>());
	BOOST_CHECK_EQUAL("toggle 'Pool Light'", queued["description"].get<std::string>());
	BOOST_CHECK_EQUAL("Queued", queued["state"].get<std::string>());
	BOOST_CHECK(queued["queued_at"].is_number_integer());
	BOOST_CHECK(queued["sent_at"].is_null());
	BOOST_CHECK(queued["finished_at"].is_null());

	tracker->NotifyAbandoned(id, "the panel stopped polling the controller");

	auto finished = nlohmann::json::parse(Send(boost::beast::http::verb::get, id).body());
	BOOST_CHECK_EQUAL("Failed", finished["state"].get<std::string>());
	BOOST_CHECK_EQUAL("the panel stopped polling the controller", finished["detail"].get<std::string>());
	BOOST_CHECK(finished["finished_at"].is_number_integer());
}

BOOST_AUTO_TEST_CASE(Get_UnknownId_Returns404WithCode)
{
	auto resp = Send(boost::beast::http::verb::get, "not-a-command");
	BOOST_CHECK_EQUAL(boost::beast::http::status::not_found, resp.result());
	BOOST_CHECK_EQUAL("unknown_command", nlohmann::json::parse(resp.body())["code"].get<std::string>());
}

BOOST_AUTO_TEST_CASE(Post_Returns405)
{
	BOOST_CHECK_EQUAL(boost::beast::http::status::method_not_allowed, Send(boost::beast::http::verb::post, "any").result());
}

BOOST_AUTO_TEST_CASE(CommandId_IsAddedForAnAcceptedCommandOnly)
{
	using enum Interfaces::ICommandDispatcher::CommandResult;
	const auto id = tracker->Track({ .description = "a command" });

	nlohmann::json accepted = nlohmann::json::object();
	HTTP::NoteCommandId(accepted, Success, tracker);
	BOOST_CHECK_EQUAL(id, accepted["command_id"].get<std::string>());

	nlohmann::json rejected = nlohmann::json::object();
	HTTP::NoteCommandId(rejected, Busy, tracker);
	BOOST_CHECK(!rejected.contains("command_id"));

	nlohmann::json untracked = nlohmann::json::object();
	HTTP::NoteCommandId(untracked, Success, nullptr);
	BOOST_CHECK(!untracked.contains("command_id"));
}

BOOST_AUTO_TEST_CASE(WebSocket_AnnouncesAFinishedCommand)
{
	HTTP::WebSocket_Equipment handler(*this);
	const auto connection = handler.OnOpen();
	BOOST_REQUIRE(handler.DequeueMessage(connection).has_value());   // the initial SystemStateUpdate

	const auto id = tracker->Track({ .description = "a command" });
	tracker->NotifyAbandoned(id, "why");
	tracker->Poll();

	const auto message = handler.DequeueMessage(connection);
	BOOST_REQUIRE(message.has_value());
	const auto event = nlohmann::json::parse(*message);
	BOOST_CHECK_EQUAL("CommandOutcome", event["type"].get<std::string>());
	BOOST_CHECK_EQUAL(id, event["payload"]["command_id"].get<std::string>());
	BOOST_CHECK_EQUAL("Failed", event["payload"]["state"].get<std::string>());
	BOOST_CHECK_EQUAL("why", event["payload"]["detail"].get<std::string>());
	BOOST_CHECK(!handler.DequeueMessage(connection).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
