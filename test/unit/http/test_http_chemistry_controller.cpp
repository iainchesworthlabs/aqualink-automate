#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include <boost/beast/http/verb.hpp>
#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "auth/entitlement_vocabulary.h"
#include "http/server/server_types.h"
#include "http/webroute_equipment_chemistry_controller.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/chemistry_controller_change.h"
#include "kernel/data_hub.h"

#include "support/unit_test_hublocatorinjector.h"
#include "support/unit_test_ostream_support.h"

using namespace AqualinkAutomate;
using boost::beast::http::status;
using boost::beast::http::verb;

namespace
{
	class StubCommandDispatcher : public Interfaces::ICommandDispatcher
	{
	public:
		CommandResult result{ CommandResult::Success };
		std::optional<Kernel::ChemistryControllerChange> change;

		CommandResult ChangeChemistryController(const Kernel::ChemistryControllerChange& new_change) override { change = new_change; return result; }
		bool CanChangeChemistryController() const override { return true; }

		CommandResult ToggleByUuid(const boost::uuids::uuid&) override { return CommandResult::Success; }
		CommandResult ToggleByLabel(const std::string&) override { return CommandResult::Success; }
		CommandResult CommandByUuid(const boost::uuids::uuid&, DeviceAction) override { return CommandResult::Success; }
		CommandResult CommandByLabel(const std::string&, DeviceAction) override { return CommandResult::Success; }
		CommandResult SetPoolSetpoint(std::uint8_t) override { return CommandResult::Success; }
		CommandResult SetSpaSetpoint(std::uint8_t) override { return CommandResult::Success; }
		CommandResult SetChlorinatorPercentage(std::uint8_t, Kernel::BodyOfWaterIds) override { return CommandResult::Success; }
		CommandResult SetChlorinatorBoost(bool) override { return CommandResult::Success; }
		CommandResult SetCirculationMode(Kernel::CirculationModes) override { return CommandResult::Success; }
		CommandResult SetHeaterMode(Kernel::BodyOfWaterIds, bool) override { return CommandResult::Success; }
		CommandResult SelectIAQPageButton(std::uint8_t) override { return CommandResult::Success; }
		CommandResult CreateControllerProgram(const Scheduling::ControllerSchedule&) override { return CommandResult::Success; }
		CommandResult DeleteControllerProgram(const Scheduling::ControllerSchedule&) override { return CommandResult::Success; }
		CommandResult EditControllerProgram(const Scheduling::ControllerSchedule&, const Scheduling::ControllerSchedule&) override { return CommandResult::Success; }
		CommandResult ReadControllerPrograms() override { return CommandResult::Success; }
		bool HasControllerProgramSource() const override { return true; }
	};

	struct ChemistryControllerFixture : public Test::HubLocatorInjector
	{
		ChemistryControllerFixture()
		{
			Register(std::static_pointer_cast<Interfaces::ICommandDispatcher>(dispatcher));
		}

		HTTP::Response Send(verb method, const std::string& body = "")
		{
			HTTP::WebRoute_Equipment_ChemistryController route(*this);

			HTTP::Request request;
			request.version(11);
			request.method(method);
			request.target(HTTP::EQUIPMENT_CHEMISTRY_CONTROLLER_ROUTE_URL);
			request.body() = body;
			request.prepare_payload();
			return route.OnRequest(request);
		}

		std::shared_ptr<StubCommandDispatcher> dispatcher{ std::make_shared<StubCommandDispatcher>() };
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpRoutes_ChemistryController, ChemistryControllerFixture)

BOOST_AUTO_TEST_CASE(Get_GivesSettingsAndPossibleValues)
{
	auto body = nlohmann::json::parse(Send(verb::get).body());
	BOOST_CHECK(body["settings"].is_null());
	BOOST_CHECK(body["can_edit"].get<bool>());

	Find<Kernel::DataHub>()->ChemistryController(Kernel::ChemistryControllerSettings{ .Ph = Kernel::PhControlSettings{ .SetpointTenths = 74 } });
	body = nlohmann::json::parse(Send(verb::get).body());
	BOOST_CHECK_EQUAL(body["settings"]["ph"]["setpoint"].get<double>(), 7.4);
	BOOST_CHECK(body["settings"]["orp"].is_null());

	// The server accepts each value that it lists.
	for (const auto& [part, fields] : body["possible"].items())
	{
		for (const auto& [field, values] : fields.items())
		{
			BOOST_CHECK(!values.empty());
			for (const auto& value : values)
			{
				const nlohmann::json request{ { part, { { field, value } } } };
				BOOST_CHECK_MESSAGE(status::ok == Send(verb::post, request.dump()).result(), request.dump());
			}
		}
	}
}

BOOST_AUTO_TEST_CASE(Post_SendsOnlyTheFieldsOfTheRequest)
{
	using enum Kernel::ChemistrySettingIds;

	const auto response = Send(verb::post, R"({"orp":{"setpoint_mv":700,"feed_continuous":true,"stop_ph":false},"ph":{"setpoint":7.6,"feed_seconds":0.5}})");
	BOOST_CHECK_EQUAL(response.result(), status::ok);
	BOOST_REQUIRE(dispatcher->change.has_value());
	BOOST_CHECK(dispatcher->change.value() == (Kernel::ChemistryControllerChange{ { OrpSetpoint, 700 }, { OrpFeedTime, Kernel::CONTINUOUS_FEED }, { OrpStopPh, 0 }, { PhSetpoint, 76 }, { PhFeedTime, 500 } }));
}

// The settings control chemicals, so one incorrect field stops the full request.
BOOST_AUTO_TEST_CASE(Post_RejectsAllThatThePanelDoesNotAccept)
{
	for (const auto* body : {
		"{", "[]", "{}", "null",
		R"({"orp":{}})", R"({"orp":700})", R"({"ozone":{"setpoint_mv":700}})",
		R"({"orp":{"setpoint_mv":705}})", R"({"orp":{"setpoint_mv":-700}})", R"({"orp":{"setpoint_mv":1e300}})",
		R"({"orp":{"setpoint_mv":"700"}})", R"({"orp":{"setpoint_mv":null}})", R"({"orp":{"setpoint":7.4}})",
		R"({"ph":{"setpoint":7.45}})", R"({"ph":{"setpoint":74}})", R"({"ph":{"setpoint":0}})",
		R"({"ph":{"setpoint":7.4},"orp":{"setpoint_mv":5}})",
		R"({"orp":{"wait_for_ph":1}})", R"({"orp":{"feeder":"Liquid"}})", R"({"ph":{"chemical":"Base"}})",
		R"({"ph":{"feed_seconds":0}})", R"({"ph":{"feed_seconds":7}})", R"({"ph":{"feed_seconds":null}})",
		R"({"ph":{"feed_continuous":false}})", R"({"ph":{"feed_continuous":true,"feed_seconds":1}})" })
	{
		const auto response = Send(verb::post, body);
		BOOST_CHECK_MESSAGE(status::bad_request == response.result(), body);
		BOOST_CHECK(response.body().contains("chemistry_invalid"));
	}
	BOOST_CHECK(!dispatcher->change.has_value());
}

BOOST_AUTO_TEST_CASE(Post_ReportsWhatThePanelAnswers)
{
	using enum Interfaces::ICommandDispatcher::CommandResult;
	const std::string body{ R"({"ph":{"setpoint":7.6}})" };

	dispatcher->result = Busy;
	const auto busy = Send(verb::post, body);
	BOOST_CHECK_EQUAL(busy.result(), status::conflict);
	BOOST_CHECK(busy.body().contains("chemistry_busy"));

	dispatcher->result = InvalidValue;
	const auto wrong_limits = Send(verb::post, body);
	BOOST_CHECK_EQUAL(wrong_limits.result(), status::bad_request);
	BOOST_CHECK(wrong_limits.body().contains("chemistry_limits"));

	dispatcher->result = DeviceNotFound;
	BOOST_CHECK_EQUAL(Send(verb::post, body).result(), status::service_unavailable);
}

BOOST_AUTO_TEST_CASE(OtherMethods_AndAccess)
{
	BOOST_CHECK_EQUAL(Send(verb::delete_).result(), status::method_not_allowed);

	HTTP::WebRoute_Equipment_ChemistryController route(*this);
	BOOST_CHECK(Auth::Vocabulary::EQUIPMENT_VIEW == route.RequiredAccess(verb::get).Action);
	BOOST_CHECK(Auth::Vocabulary::EQUIPMENT_CONTROL_CHLORINATOR == route.RequiredAccess(verb::post).Action);
}

BOOST_AUTO_TEST_SUITE_END()
