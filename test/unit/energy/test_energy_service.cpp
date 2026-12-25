#include <cstdint>
#include <ctime>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/test/unit_test.hpp>
#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <nlohmann/json.hpp>

#include "energy/energy_service.h"
#include "energy/energy_settings.h"
#include "history/sqlite_db.h"
#include "http/server/server_types.h"
#include "http/webroute_energy.h"
#include "jandy/messages/jandy_message_ids.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_devices/heater_status.h"
#include "kernel/auxillary_devices/pump_status.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/energy_hub.h"
#include "kernel/preferences_hub.h"
#include "kernel/statistics_hub.h"
#include "options/options_history_options.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Kernel::AuxillaryTraitsTypes;

namespace
{
	// Local midday, so that a test crosses midnight only on purpose, in any time zone.
	std::int64_t LocalTimestamp(int hour, int minute = 0)
	{
		std::tm tm{};
		tm.tm_year = 126;
		tm.tm_mon = 1;
		tm.tm_mday = 10;
		tm.tm_hour = hour;
		tm.tm_min = minute;
		tm.tm_isdst = -1;
		return static_cast<std::int64_t>(std::mktime(&tm));
	}

	struct EnergyFixture : public Test::HubLocatorInjector
	{
		EnergyFixture()
		{
			settings.db_path = ":memory:";
			preferences->Energy.rated_watts = { { "Filter Pump", 1000.0 } };
			preferences->Energy.default_rate = 0.30;
			preferences->Energy.currency = "AUD";

			pump->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Pump);
			pump->AuxillaryTraits.Set(LabelTrait{}, std::string{ "Filter Pump" });
			pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Off);
			data_hub->Devices.Add(pump);
		}

		std::unique_ptr<Energy::EnergyService> MakeService()
		{
			auto service = std::make_unique<Energy::EnergyService>(io, *this, settings);
			service->SetClock([this]() { return now; });
			service->Start();
			return service;
		}

		void SetPump(Kernel::PumpStatuses status)
		{
			pump->AuxillaryTraits.Set(PumpStatusTrait{}, status);
			data_hub->EmitButtonStateChange(pump->Id(), (Kernel::PumpStatuses::Running == status) ? "Running" : "Off", "Filter Pump");
		}

		void BusMessage() { ++(statistics->MessageCounts[Messages::JandyMessageIds::Probe]); }

		// Let time pass on a live bus, ticking every 30 s as the timer does.
		void Run(Energy::EnergyService& service, int seconds)
		{
			for (int elapsed = 0; elapsed < seconds; elapsed += 30)
			{
				now += 30;
				BusMessage();
				service.Tick();
			}
		}

		std::vector<Energy::EnergyService::DayTotal> AllDays(Energy::EnergyService& service) { return service.Days("2000-01-01", "2100-01-01"); }

		boost::asio::io_context io;
		Options::History::HistorySettings settings;
		std::int64_t now{ LocalTimestamp(12) };
		std::shared_ptr<Kernel::DataHub> data_hub{ Find<Kernel::DataHub>() };
		std::shared_ptr<Kernel::EnergyHub> energy{ Find<Kernel::EnergyHub>() };
		std::shared_ptr<Kernel::PreferencesHub> preferences{ Find<Kernel::PreferencesHub>() };
		std::shared_ptr<Kernel::StatisticsHub> statistics{ Find<Kernel::StatisticsHub>() };
		std::shared_ptr<Kernel::AuxillaryDevice> pump{ std::make_shared<Kernel::AuxillaryDevice>() };
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_EnergyService, EnergyFixture)

BOOST_AUTO_TEST_CASE(RunTimeBecomesEnergyAndCost)
{
	auto service = MakeService();

	Run(*service, 1800);   // off
	SetPump(Kernel::PumpStatuses::Running);
	BOOST_CHECK_EQUAL(energy->EstimatedWatts, 1000.0);
	Run(*service, 3600);   // on for one hour
	SetPump(Kernel::PumpStatuses::Off);
	BOOST_CHECK_EQUAL(energy->EstimatedWatts, 0.0);
	Run(*service, 1800);   // off

	const auto days = AllDays(*service);
	BOOST_REQUIRE_EQUAL(days.size(), 1);
	BOOST_CHECK_EQUAL(days[0].date, "2026-02-10");
	BOOST_CHECK_CLOSE(days[0].kwh, 1.0, 0.001);
	BOOST_CHECK_CLOSE(days[0].cost.value(), 0.30, 0.001);
	BOOST_CHECK_EQUAL(days[0].observed_seconds, 7200);
	BOOST_REQUIRE_EQUAL(days[0].devices.size(), 1);
	BOOST_CHECK_EQUAL(days[0].devices[0].key, "Filter Pump");
	BOOST_CHECK_EQUAL(days[0].devices[0].runtime_seconds, 3600);

	BOOST_CHECK_CLOSE(energy->TotalKwh, 1.0, 0.001);
	BOOST_CHECK_CLOSE(energy->TotalCost, 0.30, 0.001);
}

BOOST_AUTO_TEST_CASE(StateChangeBetweenTicksIsTimedExactly)
{
	auto service = MakeService();
	SetPump(Kernel::PumpStatuses::Running);

	now += 10;
	BusMessage();
	SetPump(Kernel::PumpStatuses::Off);   // the event itself closes the interval
	now += 20;
	BusMessage();
	service->Tick();

	BOOST_CHECK_EQUAL(AllDays(*service).at(0).devices.at(0).runtime_seconds, 10);
}

BOOST_AUTO_TEST_CASE(PriceFollowsTheTariffWindow)
{
	preferences->Energy.windows = { { 0x7F, 12 * 60, 13 * 60, 0.50 } };
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);

	auto service = MakeService();
	Run(*service, 2 * 3600);   // 12:00-13:00 at 0.50, 13:00-14:00 at 0.30

	const auto days = AllDays(*service);
	BOOST_CHECK_CLOSE(days.at(0).kwh, 2.0, 0.001);
	BOOST_CHECK_CLOSE(days.at(0).cost.value(), 0.80, 0.001);
}

// A tariff is optional: energy is counted without one, and no cost is reported.
BOOST_AUTO_TEST_CASE(WithoutATariffThereIsEnergyButNoCost)
{
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);
	std::shared_ptr<Energy::EnergyService> service = MakeService();

	const auto set_tariff = [this](const std::string& currency, double rate)
	{
		preferences->Energy.currency = currency;
		preferences->Energy.default_rate = rate;
		preferences->EnergySettingsChangedSignal();
	};

	// Neither half of a tariff is enough on its own.
	for (const auto& [currency, rate] : std::vector<std::pair<std::string, double>>{ { "", 0.0 }, { "AUD", 0.0 }, { "", 0.30 } })
	{
		set_tariff(currency, rate);
		Run(*service, 1200);
		BOOST_CHECK(energy->Currency.empty());
		BOOST_CHECK(!service->Live().total_cost.has_value());
		BOOST_CHECK(!AllDays(*service).at(0).cost.has_value());
		BOOST_CHECK(!AllDays(*service).at(0).devices.at(0).cost.has_value());
	}
	BOOST_CHECK_CLOSE(energy->TotalKwh, 1.0, 0.001);
	BOOST_CHECK_EQUAL(energy->TotalCost, 0.0);

	const auto body = nlohmann::json::parse(HTTP::WebRoute_Energy(service).OnRequest(HTTP::Request{ boost::beast::http::verb::get, "/api/energy", 11 }).body());
	BOOST_CHECK_EQUAL(body["currency"], "");
	BOOST_CHECK(body["total_cost"].is_null());
	BOOST_CHECK(body["days"][0]["cost"].is_null());
	BOOST_CHECK(body["days"][0]["devices"][0]["cost"].is_null());

	// A tariff entered later does not turn the earlier energy into a cost of zero.
	set_tariff("AUD", 0.30);
	BOOST_CHECK_EQUAL(energy->Currency, "AUD");
	BOOST_CHECK(!AllDays(*service).at(0).cost.has_value());
	Run(*service, 3600);
	BOOST_CHECK_CLOSE(AllDays(*service).at(0).cost.value(), 0.30, 0.001);
}

BOOST_AUTO_TEST_CASE(AFreePeriodCostsZero)
{
	preferences->Energy.default_rate = 0.0;
	preferences->Energy.windows = { { 0x7F, 11 * 60, 14 * 60, 0.0 } };
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);

	auto service = MakeService();
	Run(*service, 600);

	BOOST_CHECK_EQUAL(AllDays(*service).at(0).cost.value(), 0.0);
}

BOOST_AUTO_TEST_CASE(EnergyIsSplitAtLocalMidnight)
{
	now = LocalTimestamp(23);
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);

	auto service = MakeService();
	Run(*service, 2 * 3600);

	const auto days = AllDays(*service);
	BOOST_REQUIRE_EQUAL(days.size(), 2);
	BOOST_CHECK_EQUAL(days[0].date, "2026-02-10");
	BOOST_CHECK_CLOSE(days[0].kwh, 1.0, 0.001);
	BOOST_CHECK_EQUAL(days[1].date, "2026-02-11");
	BOOST_CHECK_CLOSE(days[1].kwh, 1.0, 0.001);

	BOOST_CHECK(!days[0].complete);   // recording began at 23:00
	BOOST_CHECK(days[1].complete);    // every second of today so far was observed

	BOOST_CHECK_EQUAL(service->Days("2026-02-11", "2026-02-11").size(), 1);
	BOOST_CHECK_EQUAL(service->LocalDate(), "2026-02-11");
	BOOST_CHECK_EQUAL(service->LocalDate(1), "2026-02-10");
}

BOOST_AUTO_TEST_CASE(UnobservedTimeIsNotCounted)
{
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);
	auto service = MakeService();
	Run(*service, 60);

	// Silent bus: the last known state may no longer be true.
	now += 30;
	service->Tick();

	// The app was suspended for an hour, with traffic when it woke.
	now += 3600;
	BusMessage();
	service->Tick();

	// The clock was set back.
	now -= 600;
	BusMessage();
	service->Tick();

	BOOST_CHECK_EQUAL(AllDays(*service).at(0).devices.at(0).runtime_seconds, 60);
	BOOST_CHECK_EQUAL(AllDays(*service).at(0).observed_seconds, 60);
}

BOOST_AUTO_TEST_CASE(UnknownOrMissingDeviceLeavesTheDayUnobserved)
{
	preferences->Energy.rated_watts.emplace("Aux3", 500.0);   // not discovered
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);

	auto service = MakeService();
	Run(*service, 600);

	// The pump's own energy still counts.
	const auto days = AllDays(*service);
	BOOST_CHECK_EQUAL(days.at(0).devices.at(0).runtime_seconds, 600);
	BOOST_CHECK_EQUAL(days.at(0).observed_seconds, 0);
	BOOST_CHECK(!days.at(0).complete);
}

BOOST_AUTO_TEST_CASE(HeaterCountsOnlyWhileHeating)
{
	auto heater = std::make_shared<Kernel::AuxillaryDevice>();
	heater->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Heater);
	heater->AuxillaryTraits.Set(LabelTrait{}, std::string{ "Heat Pump" });
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, Kernel::HeaterStatuses::Enabled);
	data_hub->Devices.Add(heater);
	preferences->Energy.rated_watts = { { "Heat Pump", 5000.0 } };

	auto service = MakeService();
	Run(*service, 600);
	BOOST_CHECK(AllDays(*service).at(0).devices.empty());

	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, Kernel::HeaterStatuses::Heating);
	service->Tick();
	BOOST_CHECK_EQUAL(energy->EstimatedWatts, 5000.0);
}

BOOST_AUTO_TEST_CASE(AuxIsKeyedByItsHardwareId)
{
	auto aux = std::make_shared<Kernel::AuxillaryDevice>();
	aux->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	aux->AuxillaryTraits.Set(HardwareLabelTrait{}, std::string{ "Aux3" });
	aux->AuxillaryTraits.Set(LabelTrait{}, std::string{ "Booster Pump" });
	aux->AuxillaryTraits.Set(AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::On);
	data_hub->Devices.Add(aux);
	preferences->Energy.rated_watts = { { "Aux3", 750.0 } };

	auto service = MakeService();
	Run(*service, 60);

	const auto device = AllDays(*service).at(0).devices.at(0);
	BOOST_CHECK_EQUAL(device.key, "Aux3");
	BOOST_CHECK_EQUAL(device.label, "Booster Pump");
}

BOOST_AUTO_TEST_CASE(NothingIsRecordedWithoutARatedWattage)
{
	preferences->Energy = {};
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);

	auto service = MakeService();
	Run(*service, 600);

	BOOST_CHECK(AllDays(*service).empty());
	BOOST_CHECK(!energy->Enabled);
	BOOST_CHECK_EQUAL(service->Devices().size(), 1);   // still listed, so a wattage can be entered
}

BOOST_AUTO_TEST_CASE(SettingsChangeAppliesFromNowAndSignalsAvailability)
{
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);
	auto service = MakeService();
	BOOST_CHECK(energy->Enabled);

	int signalled = 0;
	boost::signals2::scoped_connection connection = energy->AvailabilityChangedSignal.connect([&signalled]() { ++signalled; });

	Run(*service, 3600);
	preferences->Energy.rated_watts["Filter Pump"] = 2000.0;
	preferences->EnergySettingsChangedSignal();
	BOOST_CHECK_EQUAL(signalled, 0);
	Run(*service, 3600);
	BOOST_CHECK_CLOSE(energy->TotalKwh, 3.0, 0.001);

	preferences->Energy.rated_watts.clear();
	preferences->EnergySettingsChangedSignal();
	BOOST_CHECK_EQUAL(signalled, 1);
	BOOST_CHECK(!energy->Enabled);
	Run(*service, 3600);
	BOOST_CHECK_CLOSE(energy->TotalKwh, 3.0, 0.001);
}

BOOST_AUTO_TEST_CASE(TotalsSurviveARestart)
{
	const auto path = std::filesystem::temp_directory_path() / std::format("aqualink-energy-{}.db", boost::uuids::to_string(boost::uuids::random_generator()()));
	settings.db_path = path.string();
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);

	{
		auto service = MakeService();
		Run(*service, 3600);
	}

	energy->TotalKwh = 0.0;
	{
		auto service = MakeService();
		BOOST_CHECK_CLOSE(energy->TotalKwh, 1.0, 0.001);
		Run(*service, 3600);
		BOOST_CHECK_CLOSE(AllDays(*service).at(0).kwh, 2.0, 0.001);
	}

	std::error_code ec;
	for (const auto* suffix : { "", "-wal", "-shm" })
	{
		std::filesystem::remove(path.string() + suffix, ec);
	}
}

// The tables as 0.18.0-beta.1 created them.
BOOST_AUTO_TEST_CASE(OpensADatabaseFromBeforeThePricedColumn)
{
	const auto path = std::filesystem::temp_directory_path() / std::format("aqualink-energy-{}.db", boost::uuids::to_string(boost::uuids::random_generator()()));
	settings.db_path = path.string();
	{
		History::SqliteDb db(settings.db_path);
		db.Exec(
			"CREATE TABLE energy_daily (day TEXT NOT NULL, device TEXT NOT NULL, label TEXT NOT NULL, kwh REAL NOT NULL,"
			" cost REAL NOT NULL, runtime_seconds INTEGER NOT NULL, PRIMARY KEY (day, device));"
			"INSERT INTO energy_daily VALUES('2026-02-01', 'Filter Pump', 'Filter Pump', 2.0, 0.6, 7200);"
			"INSERT INTO energy_daily VALUES('2026-02-02', 'Filter Pump', 'Filter Pump', 2.0, 0.0, 7200);");
	}

	for (int start = 0; start < 2; ++start)   // the second start finds the column in place
	{
		auto service = MakeService();
		const auto days = AllDays(*service);
		BOOST_REQUIRE_EQUAL(days.size(), 2);
		BOOST_CHECK_CLOSE(days[0].cost.value(), 0.6, 0.001);
		BOOST_CHECK(!days[1].cost.has_value());
		BOOST_CHECK_CLOSE(energy->TotalKwh, 4.0, 0.001);
	}

	std::error_code ec;
	for (const auto* suffix : { "", "-wal", "-shm" })
	{
		std::filesystem::remove(path.string() + suffix, ec);
	}
}

BOOST_AUTO_TEST_CASE(WithoutAHistoryDatabaseTheTotalsRestartFromZero)
{
	settings.db_path.clear();
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);

	{
		auto service = MakeService();
		BOOST_CHECK(energy->Enabled);
		BOOST_CHECK(!service->Live().stored);
		BOOST_CHECK_EQUAL(energy->ResetTime.value(), LocalTimestamp(12));

		Run(*service, 3600);
		BOOST_CHECK_CLOSE(energy->TotalKwh, 1.0, 0.001);
		BOOST_CHECK_CLOSE(energy->TotalCost, 0.30, 0.001);
		BOOST_CHECK_CLOSE(AllDays(*service).at(0).kwh, 1.0, 0.001);
	}

	auto restarted = MakeService();
	BOOST_CHECK_EQUAL(energy->TotalKwh, 0.0);
	BOOST_CHECK_EQUAL(energy->TotalCost, 0.0);
	BOOST_CHECK_EQUAL(energy->ResetTime.value(), LocalTimestamp(13));
	BOOST_CHECK(AllDays(*restarted).empty());
}

BOOST_AUTO_TEST_CASE(Route_ReturnsDevicesAndDays)
{
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);
	std::shared_ptr<Energy::EnergyService> service = MakeService();
	Run(*service, 3600);

	HTTP::WebRoute_Energy route(service);
	const auto get = [&route](const std::string& target, boost::beast::http::verb verb = boost::beast::http::verb::get)
	{
		return route.OnRequest(HTTP::Request{ verb, target, 11 });
	};

	auto response = get("/api/energy");
	BOOST_REQUIRE(response.result() == HTTP::Status::ok);
	const auto body = nlohmann::json::parse(response.body());
	BOOST_CHECK_EQUAL(body["enabled"], true);
	BOOST_CHECK_EQUAL(body["stored"], true);
	BOOST_CHECK_EQUAL(body["currency"], "AUD");
	BOOST_CHECK_EQUAL(body["today"], "2026-02-10");
	BOOST_CHECK_EQUAL(body["from"], "2026-01-12");
	BOOST_CHECK_EQUAL(body["devices"][0]["rated_watts"], 1000.0);
	BOOST_CHECK_EQUAL(body["devices"][0]["active"], true);
	BOOST_CHECK_CLOSE(body["days"][0]["devices"][0]["kwh"].get<double>(), 1.0, 0.001);

	BOOST_CHECK(nlohmann::json::parse(get("/api/energy?from=2026-01-01&to=2026-01-31").body())["days"].empty());

	for (const auto* query : { "from=2026-02-30", "from=yesterday", "to=2026-2-1", "from=2026-02-02&to=2026-02-01" })
	{
		BOOST_CHECK_MESSAGE(get(std::string{ "/api/energy?" } + query).result() == HTTP::Status::bad_request, query);
	}
	BOOST_CHECK(get("/api/energy", boost::beast::http::verb::post).result() == HTTP::Status::method_not_allowed);

	HTTP::WebRoute_Energy disabled(nullptr);
	BOOST_CHECK(disabled.OnRequest(HTTP::Request{ boost::beast::http::verb::get, "/api/energy", 11 }).result() == HTTP::Status::service_unavailable);
}

BOOST_AUTO_TEST_SUITE_END()
