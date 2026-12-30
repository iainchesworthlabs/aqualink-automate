#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/beast/core/error.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/http/error.hpp>
#include <boost/beast/http/read.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/beast/http/write.hpp>
#include <boost/beast/version.hpp>

#include <nlohmann/json.hpp>

#include "http/server/server_types.h"
#include "http/webroute_equipment_light.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/body_of_water_ids.h"

#include "mocks/mock_beast_basicstream_with_timeout.h"
#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;

namespace
{
	// Recording dispatcher: captures light commands and returns a configurable result so the
	// test can prove invalid payloads are rejected BEFORE dispatch and that result codes map to
	// the right HTTP status.
	class StubCommandDispatcher : public Interfaces::ICommandDispatcher
	{
	public:
		CommandResult result_to_return{ CommandResult::Success };
		std::vector<std::uint8_t> levels;
		std::vector<std::string> patterns;

		CommandResult ToggleByUuid(const boost::uuids::uuid&) override { return CommandResult::Success; }
		CommandResult ToggleByLabel(const std::string&) override { return CommandResult::Success; }
		CommandResult CommandByUuid(const boost::uuids::uuid&, DeviceAction) override { return CommandResult::Success; }
		CommandResult CommandByLabel(const std::string&, DeviceAction) override { return CommandResult::Success; }
		CommandResult SetPoolSetpoint(std::uint8_t) override { return CommandResult::Success; }
		CommandResult SetSpaSetpoint(std::uint8_t) override { return CommandResult::Success; }
		CommandResult SetChlorinatorPercentage(std::uint8_t, AqualinkAutomate::Kernel::BodyOfWaterIds) override { return CommandResult::Success; }
		CommandResult SetChlorinatorBoost(bool) override { return CommandResult::Success; }
		CommandResult SetCirculationMode(Kernel::CirculationModes) override { return CommandResult::Success; }
		CommandResult SetHeaterMode(Kernel::BodyOfWaterIds, bool) override { return CommandResult::Success; }
		CommandResult SetLightLevel(const boost::uuids::uuid&, std::uint8_t percent) override { levels.push_back(percent); return result_to_return; }
		CommandResult SetLightPattern(const boost::uuids::uuid&, std::string_view name) override { patterns.emplace_back(name); return result_to_return; }
		CommandResult SelectIAQPageButton(std::uint8_t) override { return CommandResult::Success; }
		CommandResult CreateControllerProgram(const Scheduling::ControllerSchedule&) override { return CommandResult::Success; }
		CommandResult DeleteControllerProgram(const Scheduling::ControllerSchedule&) override { return CommandResult::Success; }
		CommandResult EditControllerProgram(const Scheduling::ControllerSchedule&, const Scheduling::ControllerSchedule&) override { return CommandResult::Success; }
		CommandResult ReadControllerPrograms() override { return CommandResult::Success; }
		bool HasControllerProgramSource() const override { return true; }
	};

	struct LightFixture : public AqualinkAutomate::Test::HubLocatorInjector
	{
		LightFixture()
			: dispatcher(std::make_shared<StubCommandDispatcher>())
		{
			Register(std::static_pointer_cast<Interfaces::ICommandDispatcher>(dispatcher));
		}

		HTTP::Response Send(boost::beast::http::verb verb, const std::string& body, const std::string& id = "4b8c1e2a-7f3d-4a9b-bc10-2f5e6d7a8b95")
		{
			HTTP::WebRoute_Equipment_Light route(*this);

			HTTP::Request req;
			req.version(11);
			req.method(verb);
			req.target("/api/equipment/lights/" + id);
			req.set(boost::beast::http::field::host, "localhost.localdomain");
			req.set(boost::beast::http::field::user_agent, BOOST_BEAST_VERSION_STRING);
			req.set(boost::beast::http::field::content_type, "application/json");
			req.body() = body;
			req.prepare_payload();

			HTTP::Message msg = route.OnRequest(req);

			boost::asio::io_context ioc;
			auto exec = ioc.get_executor();
			Test::MockBeastBasicStreamWithTimeout client_stream(exec);
			Test::MockBeastBasicStreamWithTimeout server_stream(exec);
			server_stream.connect(client_stream);

			boost::beast::error_code ec;
			boost::beast::write(server_stream, std::move(msg), ec);
			BOOST_REQUIRE_MESSAGE(!ec, "Failed to write response: " << ec.message());
			server_stream.close();
			ioc.poll();

			HTTP::Response resp;
			boost::beast::flat_buffer read_buffer;
			boost::beast::http::read(client_stream, read_buffer, resp, ec);
			BOOST_REQUIRE_MESSAGE(!ec || ec == boost::beast::http::error::end_of_stream, "Failed to read response: " << ec.message());
			return resp;
		}

		HTTP::Response Post(const std::string& body) { return Send(boost::beast::http::verb::post, body); }

		std::shared_ptr<StubCommandDispatcher> dispatcher;
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpRoutes_Light, LightFixture)

BOOST_AUTO_TEST_CASE(ALevelAndAColour_AreSent)
{
	BOOST_CHECK_EQUAL(boost::beast::http::status::ok, Post(R"({"brightness_percent": 75})").result());
	BOOST_CHECK_EQUAL(boost::beast::http::status::ok, Post(R"({"light_pattern": "Blue"})").result());
	BOOST_CHECK((std::vector<std::uint8_t>{ 75 } == dispatcher->levels));
	BOOST_CHECK((std::vector<std::string>{ "Blue" } == dispatcher->patterns));
}

BOOST_AUTO_TEST_CASE(AnIncorrectBody_SendsNothing)
{
	for (const auto* body : { "{}", R"({"brightness_percent": 101})", R"({"brightness_percent": -1})", R"({"brightness_percent": 256})", R"({"brightness_percent": 50.5})",
		R"({"brightness_percent": "50"})", R"({"light_pattern": 5})", R"({"brightness_percent": 5, "light_pattern": "Blue"})", "[]", "no JSON" })
	{
		BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, Post(body).result());
	}
	BOOST_CHECK_EQUAL(boost::beast::http::status::not_found, Send(boost::beast::http::verb::post, R"({"brightness_percent": 5})", "patio").result());
	BOOST_CHECK_EQUAL(boost::beast::http::status::method_not_allowed, Send(boost::beast::http::verb::get, "").result());
	BOOST_CHECK(dispatcher->levels.empty() && dispatcher->patterns.empty());
}

BOOST_AUTO_TEST_CASE(EachFailure_HasItsOwnStatus)
{
	using enum Interfaces::ICommandDispatcher::CommandResult;
	const auto status_for = [this](auto result) { dispatcher->result_to_return = result; return Post(R"({"brightness_percent": 5})").result(); };
	BOOST_CHECK_EQUAL(boost::beast::http::status::not_found, status_for(DeviceNotFound));
	BOOST_CHECK_EQUAL(boost::beast::http::status::unprocessable_entity, status_for(UnknownEquipmentType));
	BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, status_for(InvalidValue));
	BOOST_CHECK_EQUAL(boost::beast::http::status::conflict, status_for(Busy));
	BOOST_CHECK_EQUAL(boost::beast::http::status::service_unavailable, status_for(NoSerialAdapter));
}

BOOST_AUTO_TEST_SUITE_END()
