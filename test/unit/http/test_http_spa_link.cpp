#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <boost/beast/http/status.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "auth/entitlement_vocabulary.h"
#include "http/server/server_types.h"
#include "http/webroute_equipment_spalink.h"
#include "interfaces/ispasideremotecontroller.h"
#include "kernel/data_hub.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using boost::beast::http::status;
using boost::beast::http::verb;

namespace
{
	class StubController : public Interfaces::ISpasideRemoteController
	{
	public:
		bool can_edit{ true };
		int reads{ 0 };
		AssignResult result{ AssignResult::Accepted };
		std::map<std::uint8_t, std::string> buttons;

		std::vector<RemoteState> Remotes() const override { return {}; }
		PressResult PressButton(std::uint8_t, std::uint8_t) override { return PressResult::Success; }
		AssignResult SetButtonAssignment(std::uint8_t, std::uint8_t, const std::string&) override { return result; }
		std::vector<std::string> AvailableFunctions() const override { return {}; }
		bool CanEditSpaLink() const override { return can_edit; }
		AssignResult ReadSpaLink() override { ++reads; return result; }
		AssignResult SetSpaLinkButtons(const std::map<std::uint8_t, std::string>& changes) override { buttons = changes; return result; }
	};

	struct SpaLinkRouteFixture : public Test::HubLocatorInjector
	{
		SpaLinkRouteFixture()
		{
			Register(std::static_pointer_cast<Interfaces::ISpasideRemoteController>(controller));
		}

		HTTP::Response Send(verb method, const std::string& body = "")
		{
			HTTP::WebRoute_Equipment_SpaLink route(*this);

			HTTP::Request request;
			request.version(11);
			request.method(method);
			request.target(HTTP::EQUIPMENT_SPA_LINK_ROUTE_URL);
			request.body() = body;
			request.prepare_payload();
			return route.OnRequest(request);
		}

		void CheckError(const std::string& body, status expected, const std::string& code)
		{
			const auto response = Send(verb::post, body);
			BOOST_CHECK_EQUAL(response.result(), expected);
			BOOST_CHECK_MESSAGE(response.body().contains("\"" + code + "\""), body << " gives " << response.body());
		}

		std::shared_ptr<StubController> controller{ std::make_shared<StubController>() };
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpRoutes_SpaLink, SpaLinkRouteFixture)

BOOST_AUTO_TEST_CASE(Get_GivesEachButton)
{
	auto& state = Find<Kernel::DataHub>()->SpaLink;
	state.Activity = Kernel::SpaLink::Activities::Writing;
	state.Buttons[1] = "Spa";
	state.Requested[1] = "All OFF";
	state.Functions = { "All OFF", "Spa" };

	const auto response = Send(verb::get);
	BOOST_REQUIRE_EQUAL(response.result(), status::ok);

	const auto body = nlohmann::json::parse(response.body());
	BOOST_CHECK(body["can_edit"].get<bool>());
	BOOST_CHECK_EQUAL(body["status"].get<std::string>(), "writing");
	BOOST_CHECK_EQUAL(body["functions"].size(), 2u);
	BOOST_REQUIRE_EQUAL(body["buttons"].size(), 8u);
	BOOST_CHECK(body["buttons"][0] == (nlohmann::json{ { "button", 1 }, { "function", "Spa" }, { "requested", "All OFF" } }));
	BOOST_CHECK(body["buttons"][7] == (nlohmann::json{ { "button", 8 }, { "function", nullptr }, { "requested", nullptr } }));
}

BOOST_AUTO_TEST_CASE(Post_Read_AndAssign)
{
	BOOST_CHECK_EQUAL(Send(verb::post, R"({"action":"read"})").result(), status::accepted);
	BOOST_CHECK_EQUAL(controller->reads, 1);

	BOOST_CHECK_EQUAL(Send(verb::post, R"({"action":"assign","buttons":[{"button":4,"function":"All OFF"},{"button":8,"function":"Spa"}]})").result(), status::accepted);
	BOOST_CHECK(controller->buttons == (std::map<std::uint8_t, std::string>{ { 4, "All OFF" }, { 8, "Spa" } }));
	BOOST_CHECK_EQUAL(controller->reads, 1);
}

BOOST_AUTO_TEST_CASE(Post_RejectsIncorrectRequests)
{
	CheckError("{", status::bad_request, "invalid_json");
	CheckError("[]", status::bad_request, "invalid_json");
	CheckError("{}", status::bad_request, "spa_link_invalid_action");
	CheckError(R"({"action":"assign"})", status::bad_request, "spa_link_invalid_buttons");
	CheckError(R"({"action":"assign","buttons":[]})", status::bad_request, "spa_link_invalid_buttons");
	CheckError(R"({"action":"assign","buttons":[{"button":0,"function":"Spa"}]})", status::bad_request, "spa_link_invalid_buttons");
	CheckError(R"({"action":"assign","buttons":[{"button":9,"function":"Spa"}]})", status::bad_request, "spa_link_invalid_buttons");
	CheckError(R"({"action":"assign","buttons":[{"button":1,"function":""}]})", status::bad_request, "spa_link_invalid_buttons");
	CheckError(R"({"action":"assign","buttons":[{"button":1,"function":"Spa"},{"button":1,"function":"All OFF"}]})", status::bad_request, "spa_link_invalid_buttons");
	BOOST_CHECK(controller->buttons.empty());
	BOOST_CHECK_EQUAL(controller->reads, 0);
}

BOOST_AUTO_TEST_CASE(Post_ReportsWhatTheControllerAnswers)
{
	using enum Interfaces::ISpasideRemoteController::AssignResult;

	const std::string assign{ R"({"action":"assign","buttons":[{"button":1,"function":"Spa"}]})" };
	controller->result = InvalidRequest;
	CheckError(assign, status::bad_request, "spa_link_unknown_function");
	controller->result = Busy;
	CheckError(assign, status::conflict, "spaside_controller_busy");
	controller->result = NotAvailable;
	CheckError(assign, status::service_unavailable, "spa_link_not_available");
}

BOOST_AUTO_TEST_CASE(OtherMethods_AndAccess)
{
	BOOST_CHECK_EQUAL(Send(verb::delete_).result(), status::method_not_allowed);

	HTTP::WebRoute_Equipment_SpaLink route(*this);
	BOOST_CHECK(Auth::Vocabulary::EQUIPMENT_VIEW == route.RequiredAccess(verb::get).Action);
	BOOST_CHECK(Auth::Vocabulary::EQUIPMENT_CONTROL_SPASIDE == route.RequiredAccess(verb::post).Action);
}

BOOST_AUTO_TEST_SUITE_END()
