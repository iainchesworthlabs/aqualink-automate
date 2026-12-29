#include <string>

#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "options/saved_settings.h"
#include "setup/setup_settings.h"

using namespace AqualinkAutomate;
using json = nlohmann::json;

namespace
{
	struct SetupSettingsFixture
	{
		Options::SavedSettings Saved{};
		Setup::SetupSettings Current{};

		auto Apply(const json& body) const { return Setup::ApplySetupRequest(body, Saved, Current, "/state"); }

		std::string ErrorCode(const json& body) const
		{
			const auto result = Apply(body);
			return result.has_value() ? std::string{} : result.error().Code;
		}
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_SetupSettings, SetupSettingsFixture)

BOOST_AUTO_TEST_CASE(Connection_ReplacesTheWholeGroup)
{
	Saved.Entries = { { "serial-port", "/dev/ttyUSB0" }, { "baudrate", "9600" }, { "history-db", "/data/history.db" } };

	const auto result = Apply({ { "connection", { { "type", "network" }, { "remote_serial_port", "pool.lan:4001" }, { "transport", "raw" } } }, { "emulation", { { "enabled", false } } } });

	BOOST_REQUIRE(result.has_value());
	const Options::SettingsEntries expected{ { "remote-serial-port", "pool.lan:4001" }, { "rawtcp", "true" }, { "jandy-disable-emulation", "true" }, { "history-db", "/data/history.db" } };
	BOOST_TEST((expected == *result));
}

BOOST_AUTO_TEST_CASE(Connection_NeedsADecisionAboutEmulation)
{
	const json connection{ { "connection", { { "type", "local" }, { "serial_port", "/dev/ttyUSB1" } } } };

	BOOST_TEST(ErrorCode(connection) == "invalid_request");

	Saved.CommandLineOptions = { "jandy-auto-startup" };
	BOOST_TEST(Apply(connection).has_value());
}

BOOST_AUTO_TEST_CASE(LockedGroup_IsRefused)
{
	Saved.CommandLineOptions = { "mqtt-host" };

	BOOST_TEST(ErrorCode({ { "mqtt", { { "enabled", false } } } }) == "setting_locked");
	BOOST_TEST(Setup::LockedGroups(Saved).contains("mqtt"));
	BOOST_TEST(Setup::LockedGroups(Saved).size() == 1u);
}

BOOST_AUTO_TEST_CASE(BrokerPassword_IsKeptOnlyForTheSameHost)
{
	Current.Broker = { .Enabled = true, .Host = "broker.lan", .Password = "secret" };

	const auto same = Apply({ { "mqtt", { { "enabled", true }, { "host", "broker.lan" }, { "port", 8883 }, { "tls", true } } } });
	BOOST_REQUIRE(same.has_value());
	BOOST_TEST(same->at("mqtt-password") == "secret");
	BOOST_TEST(same->at("mqtt-port") == "8883");

	const auto other = Apply({ { "mqtt", { { "enabled", true }, { "host", "elsewhere.example" } } } });
	BOOST_REQUIRE(other.has_value());
	BOOST_TEST(!other->contains("mqtt-password"));

	BOOST_TEST(Setup::ToJson(Current).dump().find("secret") == std::string::npos);
}

BOOST_AUTO_TEST_CASE(Files_AreChosenByTheApplication)
{
	Current.HistoryDatabase = "/data/history.db";

	const auto result = Apply({ { "history", { { "enabled", true }, { "path", "/etc/passwd" } } }, { "schedules", { { "enabled", true } } } });
	BOOST_REQUIRE(result.has_value());
	BOOST_TEST(result->at("history-db") == "/data/history.db");
	BOOST_TEST(result->at("schedules-file") == (std::filesystem::path{ "/state" } / "schedules.json").string());

	const auto off = Apply({ { "history", { { "enabled", false } } } });
	BOOST_REQUIRE(off.has_value());
	BOOST_TEST(off->at("history-db").empty());
}

BOOST_AUTO_TEST_CASE(Matter_IsIndependentOfMqtt)
{
	Saved.Entries = { { "mqtt", "true" }, { "mqtt-host", "broker.lan" } };

	const auto off = Apply({ { "matter", { { "enabled", false } } } });
	BOOST_REQUIRE(off.has_value());
	const Options::SettingsEntries expected{ { "mqtt", "true" }, { "mqtt-host", "broker.lan" }, { "matter", "false" } };
	BOOST_TEST((expected == *off));

	const auto instead = Apply({ { "mqtt", { { "enabled", false } } }, { "matter", { { "enabled", true } } } });
	BOOST_REQUIRE(instead.has_value());
	BOOST_TEST(instead->at("mqtt") == "false");
	BOOST_TEST(instead->at("matter") == "true");
	BOOST_TEST(!instead->contains("mqtt-host"));

	Saved.CommandLineOptions = { "matter" };
	BOOST_TEST(ErrorCode({ { "matter", { { "enabled", true } } } }) == "setting_locked");
	BOOST_TEST(Setup::LockedGroups(Saved).size() == 1u);
}

BOOST_AUTO_TEST_CASE(BadRequests_AreRefused)
{
	BOOST_TEST(ErrorCode({ { "matter", { { "enabled", "yes" } } } }) == "invalid_request");
	BOOST_TEST(ErrorCode(json::array()) == "invalid_request");
	BOOST_TEST(ErrorCode(json::object()) == "invalid_request");
	BOOST_TEST(ErrorCode({ { "history", true } }) == "invalid_request");
	BOOST_TEST(ErrorCode({ { "emulation", { { "enabled", "yes" } } } }) == "invalid_request");
	BOOST_TEST(ErrorCode({ { "mqtt", { { "enabled", true } } } }) == "invalid_request");
	BOOST_TEST(ErrorCode({ { "mqtt", { { "enabled", true }, { "host", "broker.lan" }, { "port", 70000 } } } }) == "invalid_request");
	BOOST_TEST(ErrorCode({ { "connection", { { "type", "local" } } }, { "emulation", { { "enabled", false } } } }) == "invalid_request");
}

BOOST_AUTO_TEST_SUITE_END()
