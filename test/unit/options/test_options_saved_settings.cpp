#include <expected>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "jandy/options/options_jandy.h"
#include "options/options.h"
#include "options/saved_settings.h"

using namespace AqualinkAutomate;
namespace fs = std::filesystem;

namespace
{
	struct SavedSettingsFixture
	{
		fs::path Root{ fs::temp_directory_path() / "aqualink_saved_settings_tests" };
		fs::path SavedFile{ Root / "state" / "settings.conf" };
		fs::path ConfigFile{ Root / "app.conf" };

		SavedSettingsFixture()
		{
			fs::remove_all(Root);
			fs::create_directories(SavedFile.parent_path());
			WriteConfig("");
		}

		~SavedSettingsFixture()
		{
			std::error_code ignored;
			fs::remove_all(Root, ignored);
		}

		void WriteConfig(const std::string& text) const
		{
			std::ofstream(ConfigFile, std::ios::trunc) << "settings-file = " << SavedFile.string() << '\n' << text;
		}

		void Save(const Options::SettingsEntries& entries) const
		{
			const auto written = Options::WriteSavedSettings(SavedFile, entries);
			BOOST_REQUIRE_MESSAGE(written.has_value(), written.error_or(""));
		}

		std::expected<Options::Settings, ErrorCodes::Options_ErrorCodes> Run(std::vector<std::string> arguments = {}, std::optional<Options::SettingsEntries> candidate = std::nullopt) const
		{
			arguments.insert(arguments.begin(), { "program", "--config", ConfigFile.string() });
			std::vector<char*> argv;
			for (auto& argument : arguments)
			{
				argv.push_back(argument.data());
			}

			return Options::Initialise()
				| Options::Add(Options::App::OptionsProcessor{})
				| Options::Add(Options::Mqtt::OptionsProcessor{})
				| Options::Add(Options::Serial::OptionsProcessor{})
				| Options::Add(Jandy::Options::OptionsProcessor{})
				| Options::Parse(static_cast<int>(argv.size()), argv.data())
				| Options::ParseSavedSettingsAndConfigFile(std::move(candidate))
				| Options::Validate()
				| Options::Process(Options::App::OptionsProcessor{}, Options::Mqtt::OptionsProcessor{}, Options::Serial::OptionsProcessor{}, Jandy::Options::OptionsProcessor{})
				| Options::Finalise();
		}

		template<typename AREA>
		AREA Get(std::vector<std::string> arguments = {}) const
		{
			const auto settings = Run(std::move(arguments));
			BOOST_REQUIRE(settings.has_value());
			const auto area = settings->Get<AREA>();
			BOOST_REQUIRE(area.has_value());
			return area->get();
		}
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_OptionsSavedSettings, SavedSettingsFixture)

BOOST_AUTO_TEST_CASE(WithoutSavedSettings_TheConfigurationFileApplies)
{
	WriteConfig("serial-port = /dev/from-config\n");
	BOOST_CHECK_EQUAL(Get<Options::Serial::SerialSettings>().serial_port, "/dev/from-config");
	BOOST_CHECK(Get<Options::SavedSettings>().File == SavedFile);
}

// The configuration file has a local port and the saved settings a network port:
// together they are a conflict, so the saved connection must replace the other one.
BOOST_AUTO_TEST_CASE(SavedConnection_ReplacesTheWholeConnectionOfTheConfigurationFile)
{
	WriteConfig("serial-port = /dev/from-config\nbaudrate = 19200\nmqtt-host = broker-from-config\n");
	Save({ { "remote-serial-port", "10.0.0.5:8899" }, { "rawtcp", "true" } });

	const auto serial = Get<Options::Serial::SerialSettings>();
	BOOST_CHECK(serial.UsingRemoteSerialPort());
	BOOST_CHECK(serial.use_rawtcp);
	BOOST_CHECK_EQUAL(serial.baud_rate, 9600);
	BOOST_CHECK_EQUAL(Get<Options::Mqtt::MqttSettings>().broker_host, "broker-from-config");
}

BOOST_AUTO_TEST_CASE(CommandLineConnection_ReplacesTheWholeSavedConnection)
{
	Save({ { "remote-serial-port", "10.0.0.5:8899" }, { "rawtcp", "true" }, { "mqtt", "true" }, { "mqtt-host", "saved-broker" } });

	const auto serial = Get<Options::Serial::SerialSettings>({ "--serial-port", "/dev/from-command-line" });
	BOOST_CHECK(!serial.UsingRemoteSerialPort());
	BOOST_CHECK(!serial.use_rawtcp);
	BOOST_CHECK_EQUAL(serial.serial_port, "/dev/from-command-line");

	const auto saved = Get<Options::SavedSettings>({ "--serial-port", "/dev/from-command-line" });
	BOOST_CHECK(saved.IsLocked("remote-serial-port"));
	BOOST_CHECK(!saved.IsLocked("mqtt-host"));
	BOOST_CHECK_EQUAL(Get<Options::Mqtt::MqttSettings>({ "--serial-port", "/dev/from-command-line" }).broker_host, "saved-broker");
}

BOOST_AUTO_TEST_CASE(SavedFalse_TurnsOffAnOptionOfTheConfigurationFile)
{
	WriteConfig("mqtt = true\nhome-assistant = true\nmqtt-password = config-password\n");
	BOOST_CHECK(Get<Options::Mqtt::MqttSettings>().enabled);

	Save({ { "mqtt", "false" } });
	const auto mqtt = Get<Options::Mqtt::MqttSettings>();
	BOOST_CHECK(!mqtt.enabled);
	BOOST_CHECK(mqtt.password.empty());
}

// This file is corrected in the web UI, so it must never stop the application.
BOOST_AUTO_TEST_CASE(BadSavedValue_IsIgnoredWithTheRestOfTheFile)
{
	WriteConfig("serial-port = /dev/from-config\n");
	std::ofstream(SavedFile) << "serial-port = /dev/saved\nbaudrate = fast\n";

	const auto serial = Get<Options::Serial::SerialSettings>();
	BOOST_CHECK_EQUAL(serial.serial_port, "/dev/from-config");
	BOOST_CHECK_EQUAL(serial.baud_rate, 9600);
}

BOOST_AUTO_TEST_CASE(OptionThatMayNotBeSaved_IsIgnoredAndRefused)
{
	std::ofstream(SavedFile) << "config = /etc/passwd\nserial-port = /dev/saved\n";
	const auto entries = Options::ReadSavedSettings(SavedFile);
	BOOST_REQUIRE(entries.has_value());
	BOOST_CHECK_EQUAL(entries->size(), 1);

	BOOST_CHECK(!Options::WriteSavedSettings(SavedFile, { { "config", "/etc/passwd" } }).has_value());
	BOOST_CHECK(!Options::WriteSavedSettings(SavedFile, { { "mqtt-host", "broker\nconfig = x" } }).has_value());
	BOOST_CHECK(!Options::WriteSavedSettings(SavedFile, { { "mqtt-password", "space at the end " } }).has_value());
}

BOOST_AUTO_TEST_CASE(SavedValues_SurviveUnchanged)
{
	const Options::SettingsEntries entries{ { "mqtt", "true" }, { "mqtt-password", "--p=a#s\"s w\\ord" }, { "mqtt-username", "" } };
	Save(entries);
	const auto read = Options::ReadSavedSettings(SavedFile);
	BOOST_REQUIRE(read.has_value());
	BOOST_CHECK(*read == entries);
	BOOST_CHECK_EQUAL(Get<Options::Mqtt::MqttSettings>().password, "--p=a#s\"s w\\ord");
}

BOOST_AUTO_TEST_CASE(Candidate_IsCheckedWithoutBeingSaved)
{
	Save({ { "serial-port", "/dev/saved" } });

	BOOST_CHECK(Run({}, Options::SettingsEntries{ { "remote-serial-port", "10.0.0.5:8899" } }).has_value());
	BOOST_CHECK(!Run({}, Options::SettingsEntries{ { "baudrate", "fast" } }).has_value());
	BOOST_CHECK(!Run({}, Options::SettingsEntries{ { "serial-port", "/dev/a" }, { "remote-serial-port", "10.0.0.5:8899" } }).has_value());
	BOOST_CHECK_EQUAL(Get<Options::Serial::SerialSettings>().serial_port, "/dev/saved");
}

BOOST_AUTO_TEST_CASE(EmptySettingsFileOption_TurnsSavingOff)
{
	Save({ { "serial-port", "/dev/saved" } });
	WriteConfig("");
	const auto saved = Get<Options::SavedSettings>({ "--settings-file", "" });
	BOOST_CHECK(saved.File.empty());
	BOOST_CHECK(saved.Entries.empty());
	BOOST_CHECK(!Options::WriteSavedSettings(saved.File, { { "serial-port", "/dev/x" } }).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
