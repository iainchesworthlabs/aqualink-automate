#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/test/unit_test.hpp>

#include <nlohmann/json.hpp>

#include "auth/subject.h"
#include "http/webroute_setup.h"
#include "options/saved_settings.h"
#include "utility/offload_pool.h"

using namespace AqualinkAutomate;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
	using boost::beast::http::verb;
	using Status = boost::beast::http::status;

	struct SetupRoutesFixture
	{
		fs::path Root{ fs::temp_directory_path() / "aqualink_http_setup_tests" };
		boost::asio::io_context IoContext;
		HTTP::SetupRouteContext::ConnectionState Connection{ .Error = "No such file or directory" };
		std::shared_ptr<HTTP::SetupRouteContext> Context{ std::make_shared<HTTP::SetupRouteContext>() };

		SetupRoutesFixture()
		{
			fs::remove_all(Root);
			Context->Saved.File = Root / "settings.conf";
			Context->Connection = [this]() { return Connection; };
			Context->Evaluate = [](const Options::SettingsEntries& entries) -> std::expected<Setup::SetupSettings, std::string>
				{
					if (entries.contains("mqtt-host") && ("invalid" == entries.at("mqtt-host")))
					{
						return std::unexpected(std::string{ "not a host" });
					}
					Setup::SetupSettings settings;
					settings.Connection.SerialPort = entries.contains("serial-port") ? entries.at("serial-port") : "/dev/ttyUSB0";
					settings.EmulationEnabled = !entries.contains("jandy-disable-emulation");
					return settings;
				};
			Context->Offload = std::make_shared<Utility::OffloadPool>(1);
			Context->Executor = IoContext.get_executor();
			Context->ListenDuration = std::chrono::milliseconds{ 50 };
		}

		~SetupRoutesFixture()
		{
			std::error_code ignored;
			fs::remove_all(Root, ignored);
		}

		static HTTP::Request MakeRequest(verb method, std::string_view target, const json& body = {})
		{
			HTTP::Request req{ method, target, 11 };
			req.body() = body.is_null() ? std::string{} : body.dump();
			req.prepare_payload();
			return req;
		}

		HTTP::Response Send(verb method, const json& body = {}) const
		{
			return HTTP::WebRoute_Setup{ Context }.OnRequest(MakeRequest(method, "/api/setup", body));
		}

		HTTP::Response Test(const json& body)
		{
			HTTP::WebRoute_SetupTest route{ Context };
			std::optional<HTTP::Response> answer;
			auto guard = boost::asio::make_work_guard(IoContext);
			route.OnRequestAsync(MakeRequest(verb::post, "/api/setup/test", body), [&](HTTP::Response&& response)
				{
					answer = std::move(response);
					guard.reset();
				});
			IoContext.restart();
			IoContext.run();
			BOOST_REQUIRE(answer.has_value());
			return std::move(*answer);
		}

		static json Json(const HTTP::Response& response) { return json::parse(response.body()); }
	};

	const json NEW_CONNECTION{ { "connection", { { "type", "local" }, { "serial_port", "/dev/ttyACM0" } } }, { "emulation", { { "enabled", false } } } };
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpSetup, SetupRoutesFixture)

BOOST_AUTO_TEST_CASE(NewInstallation_CanBeSetUp)
{
	const auto before = Json(Send(verb::get));
	BOOST_TEST(before["needed"].get<bool>());
	BOOST_TEST(!before["connected"].get<bool>());
	BOOST_TEST(before["connection_error"] == "No such file or directory");
	BOOST_TEST(before["change_blocked"].is_null());
	BOOST_TEST(!before["restart_required"].get<bool>());

	const auto saved = Send(verb::put, NEW_CONNECTION);
	BOOST_TEST(saved.result() == Status::ok);
	BOOST_TEST(Json(saved)["restart_required"].get<bool>());

	const auto after = Json(Send(verb::get));
	BOOST_TEST(after["restart_required"].get<bool>());
	BOOST_TEST(after["settings"]["connection"]["serial_port"] == "/dev/ttyACM0");
	BOOST_TEST(!after["settings"]["emulation"]["enabled"].get<bool>());
}

BOOST_AUTO_TEST_CASE(WorkingInstallation_NeedsAuthenticationToChange)
{
	Connection = { .Open = true, .MessagesReceived = 1 };

	BOOST_TEST(Json(Send(verb::get))["change_blocked"] == "authentication_needed");
	BOOST_TEST(Send(verb::put, NEW_CONNECTION).result() == Status::forbidden);
	BOOST_TEST(Test(NEW_CONNECTION["connection"]).result() == Status::forbidden);
	BOOST_TEST(!fs::exists(Context->Saved.File));

	Context->AuthEnabled = true;
	BOOST_TEST(Json(Send(verb::get))["change_blocked"].is_null());
	BOOST_TEST(Send(verb::put, NEW_CONNECTION).result() == Status::ok);
}

BOOST_AUTO_TEST_CASE(SettingsThatWouldStopTheStart_AreNotSaved)
{
	const auto response = Send(verb::put, { { "mqtt", { { "enabled", true }, { "host", "invalid" } } } });

	BOOST_TEST(response.result() == Status::unprocessable_entity);
	BOOST_TEST(Json(response)["code"] == "settings_invalid");
	BOOST_TEST(!fs::exists(Context->Saved.File));
}

BOOST_AUTO_TEST_CASE(NoSettingsFile_IsReported)
{
	Context->Saved.File.clear();

	BOOST_TEST(Json(Send(verb::get))["change_blocked"] == "no_settings_file");
	BOOST_TEST(Send(verb::put, NEW_CONNECTION).result() == Status::conflict);
}

BOOST_AUTO_TEST_CASE(ConnectionTest_ReportsAPortThatDoesNotOpen)
{
	const auto response = Test({ { "type", "local" }, { "serial_port", "/does/not/exist" } });

	BOOST_TEST(response.result() == Status::ok);
	BOOST_TEST(Json(response)["outcome"] == "open_failed");
	BOOST_TEST(!Json(response)["detail"].is_null());
}

BOOST_AUTO_TEST_CASE(ConnectionTest_RefusesThePortInUse)
{
	Connection = { .Open = true };

	const auto response = Test({ { "type", "local" }, { "serial_port", "/dev/ttyUSB0" } });
	BOOST_TEST(response.result() == Status::conflict);
	BOOST_TEST(Json(response)["code"] == "connection_in_use");
	BOOST_TEST(Test({ { "type", "local" } }).result() == Status::bad_request);
}

BOOST_AUTO_TEST_CASE(SerialPorts_AreListed)
{
	HTTP::WebRoute_SetupSerialPorts route;

	BOOST_TEST(Json(route.OnRequest(MakeRequest(verb::get, "/api/setup/serial-ports")))["ports"].is_array());
	BOOST_TEST(route.OnRequest(MakeRequest(verb::post, "/api/setup/serial-ports")).result() == Status::method_not_allowed);
}

BOOST_AUTO_TEST_SUITE_END()
