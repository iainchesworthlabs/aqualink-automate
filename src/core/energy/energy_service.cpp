#include <algorithm>
#include <charconv>
#include <chrono>
#include <ctime>
#include <exception>
#include <format>
#include <source_location>
#include <utility>

#include "energy/energy_service.h"
#include "energy/energy_settings.h"
#include "history/sqlite_db.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_devices/chlorinator_status.h"
#include "kernel/auxillary_devices/heater_status.h"
#include "kernel/auxillary_devices/pump_status.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/energy_hub.h"
#include "kernel/hub_events/data_hub_config_event.h"
#include "kernel/hub_events/data_hub_config_event_button_state_change.h"
#include "kernel/hub_locator.h"
#include "kernel/preferences_hub.h"
#include "kernel/statistics_hub.h"
#include "logging/logging.h"
#include "platform/safe_ctime.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Energy
{
	namespace
	{
		constexpr double WATT_SECONDS_PER_KWH = 3600.0 * 1000.0;

		std::int64_t SystemClockSeconds()
		{
			return std::chrono::duration_cast<std::chrono::seconds>(
				std::chrono::system_clock::now().time_since_epoch()).count();
		}

		std::tm LocalTime(std::int64_t ts)
		{
			std::tm tm{};
			(void)Platform::SafeLocalTime(tm, static_cast<std::time_t>(ts));
			return tm;
		}

		std::string FormatDate(const std::tm& tm)
		{
			return std::format("{:04}-{:02}-{:02}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
		}

		// Unix time of local midnight at the start of the day `offset` days from `tm`.
		// mktime normalises an out-of-range day of the month and applies daylight saving,
		// so consecutive midnights are 23, 24 or 25 hours apart as appropriate.
		std::int64_t LocalMidnight(std::tm tm, int offset)
		{
			tm.tm_mday += offset;
			tm.tm_hour = 0;
			tm.tm_min = 0;
			tm.tm_sec = 0;
			tm.tm_isdst = -1;
			return static_cast<std::int64_t>(std::mktime(&tm));
		}

		std::tm ParseDate(const std::string& date)
		{
			const auto number = [&date](std::size_t offset, std::size_t length)
			{
				int value = 0;
				(void)std::from_chars(date.data() + offset, date.data() + offset + length, value);
				return value;
			};

			std::tm tm{};
			tm.tm_year = number(0, 4) - 1900;
			tm.tm_mon = number(5, 2) - 1;
			tm.tm_mday = number(8, 2);
			return tm;
		}

		// Whether the device is drawing its rated power, or empty when its state is not
		// known. A heater that is Enabled is waiting for demand, not heating.
		std::optional<bool> IsActive(const Kernel::AuxillaryDevice& device)
		{
			using namespace Kernel::AuxillaryTraitsTypes;

			const auto& traits = device.AuxillaryTraits;

			if (const auto status = traits.TryGet(PumpStatusTrait{}); status.has_value())
			{
				if (Kernel::PumpStatuses::Unknown == status.value()) { return std::nullopt; }
				return (Kernel::PumpStatuses::Running == status.value());
			}
			if (const auto status = traits.TryGet(HeaterStatusTrait{}); status.has_value())
			{
				if (Kernel::HeaterStatuses::Unknown == status.value()) { return std::nullopt; }
				return (Kernel::HeaterStatuses::Heating == status.value());
			}
			if (const auto status = traits.TryGet(ChlorinatorStatusTrait{}); status.has_value())
			{
				if (Kernel::ChlorinatorStatuses::Unknown == status.value()) { return std::nullopt; }
				return (Kernel::ChlorinatorStatuses::On == status.value());
			}
			if (const auto status = traits.TryGet(AuxillaryStatusTrait{}); status.has_value())
			{
				using enum Kernel::AuxillaryStatuses;
				if (Unknown == status.value() || Pending == status.value()) { return std::nullopt; }
				return (On == status.value());
			}

			return std::nullopt;
		}
	}
	// unnamed namespace

	std::string DeviceKey(const Kernel::AuxillaryDevice& device)
	{
		using namespace Kernel::AuxillaryTraitsTypes;

		if (const auto hardware = device.AuxillaryTraits.TryGet(HardwareLabelTrait{}); hardware.has_value() && !hardware.value().empty())
		{
			return hardware.value();
		}
		return device.AuxillaryTraits.TryGet(LabelTrait{}).value_or(std::string{});
	}

	EnergyService::EnergyService(boost::asio::io_context& io_context, Kernel::HubLocator& hub_locator, const Options::History::HistorySettings& settings) :
		m_Settings(settings),
		m_DataHub(hub_locator.Find<Kernel::DataHub>()),
		m_EnergyHub(hub_locator.Find<Kernel::EnergyHub>()),
		m_PreferencesHub(hub_locator.Find<Kernel::PreferencesHub>()),
		m_StatisticsHub(hub_locator.Find<Kernel::StatisticsHub>()),
		m_Clock(SystemClockSeconds),
		m_Timer(io_context)
	{
	}

	EnergyService::~EnergyService()
	{
		try { Stop(); } catch (...) { /* nothing may escape a destructor */ }  // NOSONAR(cpp:S1048) — destructor boundary: cleanup must not throw
	}

	void EnergyService::Start()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EnergyService::Start", std::source_location::current());

		if (m_IsRunning)
		{
			return;
		}

		// A second connection to the history database. Both services run on the main
		// loop and finish each transaction before returning, so they never contend.
		const bool stored = !m_Settings.db_path.empty();
		m_Db = std::make_unique<History::SqliteDb>(stored ? m_Settings.db_path : std::string{ ":memory:" });
		m_Db->Exec("PRAGMA journal_mode=WAL;");
		m_Db->Exec("PRAGMA synchronous=NORMAL;");
		m_Db->Exec(
			"CREATE TABLE IF NOT EXISTS energy_daily ("
			"  day TEXT NOT NULL,"
			"  device TEXT NOT NULL,"
			"  label TEXT NOT NULL,"
			"  kwh REAL NOT NULL,"
			"  cost REAL NOT NULL,"
			"  runtime_seconds INTEGER NOT NULL,"
			"  PRIMARY KEY (day, device));"
			"CREATE TABLE IF NOT EXISTS energy_coverage ("
			"  day TEXT PRIMARY KEY,"
			"  observed_seconds INTEGER NOT NULL);");
		AddPricedColumn();

		m_IsRunning = true;
		m_LastTs = m_Clock();
		m_LastMessageCount = MessageCount();
		m_EnergyHub->ResetTime = stored ? std::nullopt : std::optional<std::int64_t>(m_LastTs);

		LoadTotals();
		Snapshot();
		PublishAvailability();

		m_ConfigConn = m_DataHub->ConfigUpdateSignal.connect(
			[this](const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event) { OnConfigEvent(event); });

		// Close the current interval first. It keeps the old wattages, which are in the
		// snapshot, but takes the new price; that affects at most one tick.
		m_SettingsConn = m_PreferencesHub->EnergySettingsChangedSignal.connect(
			[this]() { Tick(); PublishAvailability(); });

		ScheduleTick();

		LogInfo(Channel::Main, [stored] { return std::format("Energy service started ({})", stored ? "totals in the history database" : "totals in memory only, because there is no history database"); });
	}

	// `priced` separates energy that cost nothing from energy used while there was no
	// tariff. Databases written by 0.18.0-beta.1 do not have the column.
	void EnergyService::AddPricedColumn()
	{
		{
			History::SqliteStmt stmt(*m_Db, "SELECT COUNT(*) FROM pragma_table_info('energy_daily') WHERE name = 'priced'");
			if (stmt.Step() && stmt.ColumnInt64(0) > 0)
			{
				return;
			}
		}

		History::SqliteTransaction txn(*m_Db);
		m_Db->Exec(
			"ALTER TABLE energy_daily ADD COLUMN priced INTEGER NOT NULL DEFAULT 0;"
			"UPDATE energy_daily SET priced = 1 WHERE cost > 0;");
		txn.Commit();
	}

	void EnergyService::Stop()
	{
		if (!m_IsRunning)
		{
			return;
		}

		Tick();

		m_IsRunning = false;
		m_ConfigConn.disconnect();
		m_SettingsConn.disconnect();
		m_Timer.cancel();
		m_Db.reset();
	}

	void EnergyService::Tick()
	{
		if (!m_IsRunning)
		{
			return;
		}

		try
		{
			Advance();
			Snapshot();
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: reached from an asio completion handler and signal slots; a storage error must not escape into the main loop
		{
			LogWarning(Channel::Main, [&ex] { return std::format("Energy accounting failed: {}", ex.what()); });
		}
	}

	void EnergyService::OnConfigEvent(const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event)
	{
		if (std::dynamic_pointer_cast<Kernel::DataHub_ConfigEvent_ButtonStateChange>(event))
		{
			Tick();
		}
	}

	void EnergyService::Advance()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EnergyService::Advance", std::source_location::current());

		const std::int64_t now = m_Clock();
		const std::int64_t seconds = now - m_LastTs;

		if (0 == seconds)
		{
			return;
		}

		const std::uint64_t message_count = MessageCount();
		const bool bus_active = (message_count != m_LastMessageCount);

		// Move on before writing, so that a failed write loses one interval instead of
		// being retried with states that no longer apply.
		m_LastTs = now;
		m_LastMessageCount = message_count;

		if (seconds > 0 && seconds <= MAX_INTERVAL_SECONDS && bus_active)
		{
			Record(now, seconds);
		}
	}

	void EnergyService::Record(std::int64_t now, std::int64_t seconds)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EnergyService::Record", std::source_location::current());

		const auto& settings = m_PreferencesHub->Energy;

		if (m_RunningDevices.empty() && !m_AllStatesKnown)
		{
			return;
		}

		// The whole interval takes the day and price at its start. Intervals are normally
		// at most TICK_SECONDS long, so the error at a boundary is negligible.
		const std::tm start = LocalTime(now - seconds);
		const std::string day = FormatDate(start);
		const bool priced = settings.HasTariff();
		const double rate = priced ? settings.RateAt((start.tm_wday + 6) % 7, (start.tm_hour * 60) + start.tm_min) : 0.0;

		double interval_kwh = 0.0;

		History::SqliteTransaction txn(*m_Db);
		if (!m_RunningDevices.empty())
		{
			History::SqliteStmt upsert(*m_Db,
				"INSERT INTO energy_daily(day, device, label, kwh, cost, runtime_seconds, priced) VALUES(?, ?, ?, ?, ?, ?, ?) "
				"ON CONFLICT(day, device) DO UPDATE SET label = excluded.label, kwh = kwh + excluded.kwh, "
				"cost = cost + excluded.cost, runtime_seconds = runtime_seconds + excluded.runtime_seconds, "
				"priced = MAX(priced, excluded.priced)");
			for (const auto& device : m_RunningDevices)
			{
				const double kwh = (device.watts * static_cast<double>(seconds)) / WATT_SECONDS_PER_KWH;
				upsert.Reset();
				upsert.Bind(1, day);
				upsert.Bind(2, device.key);
				upsert.Bind(3, device.label);
				upsert.Bind(4, kwh);
				upsert.Bind(5, kwh * rate);
				upsert.Bind(6, seconds);
				upsert.Bind(7, static_cast<std::int64_t>(priced ? 1 : 0));
				upsert.Step();
				interval_kwh += kwh;
			}
		}
		if (m_AllStatesKnown)
		{
			History::SqliteStmt upsert(*m_Db,
				"INSERT INTO energy_coverage(day, observed_seconds) VALUES(?, ?) "
				"ON CONFLICT(day) DO UPDATE SET observed_seconds = observed_seconds + excluded.observed_seconds");
			upsert.Bind(1, day);
			upsert.Bind(2, seconds);
			upsert.Step();
		}
		txn.Commit();

		m_EnergyHub->TotalKwh += interval_kwh;
		m_EnergyHub->TotalCost += interval_kwh * rate;
	}

	void EnergyService::Snapshot()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EnergyService::Snapshot", std::source_location::current());

		const auto& settings = m_PreferencesHub->Energy;

		m_RunningDevices.clear();
		double watts = 0.0;
		std::size_t known = 0;

		for (const auto& device : Devices())
		{
			if (!device.rated_watts.has_value() || !device.active.has_value())
			{
				continue;
			}

			++known;
			if (device.active.value())
			{
				m_RunningDevices.push_back({ device.key, device.label, device.rated_watts.value() });
				watts += device.rated_watts.value();
			}
		}

		m_AllStatesKnown = settings.Enabled() && (known == settings.rated_watts.size());
		m_EnergyHub->EstimatedWatts = watts;
	}

	void EnergyService::LoadTotals()
	{
		History::SqliteStmt stmt(*m_Db, "SELECT COALESCE(SUM(kwh), 0), COALESCE(SUM(cost), 0) FROM energy_daily");
		if (stmt.Step())
		{
			m_EnergyHub->TotalKwh = stmt.ColumnDouble(0);
			m_EnergyHub->TotalCost = stmt.ColumnDouble(1);
		}
	}

	void EnergyService::PublishAvailability()
	{
		const auto& settings = m_PreferencesHub->Energy;
		const std::string currency = settings.HasTariff() ? settings.currency : std::string{};
		const bool changed = (m_EnergyHub->Enabled != settings.Enabled()) || (m_EnergyHub->Currency != currency);

		m_EnergyHub->Enabled = settings.Enabled();
		m_EnergyHub->Currency = currency;

		if (changed)
		{
			m_EnergyHub->AvailabilityChangedSignal();
		}
	}

	EnergyService::LiveTotals EnergyService::Live() const
	{
		return {
			.enabled = m_EnergyHub->Enabled,
			.stored = !m_EnergyHub->ResetTime.has_value(),
			.currency = m_EnergyHub->Currency,
			.estimated_watts = m_EnergyHub->EstimatedWatts,
			.total_kwh = m_EnergyHub->TotalKwh,
			.total_cost = m_EnergyHub->Currency.empty() ? std::nullopt : std::optional<double>(m_EnergyHub->TotalCost)
		};
	}

	std::vector<EnergyService::DeviceStatus> EnergyService::Devices() const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EnergyService::Devices", std::source_location::current());

		const auto& rated_watts = m_PreferencesHub->Energy.rated_watts;

		std::vector<DeviceStatus> result;
		for (const auto& device : m_DataHub->Devices.FindByTrait(Kernel::AuxillaryTraitsTypes::AuxillaryTypeTrait{}))
		{
			if (nullptr == device)
			{
				continue;
			}

			auto key = DeviceKey(*device);
			if (key.empty() || std::ranges::contains(result, key, &DeviceStatus::key))
			{
				continue;
			}

			DeviceStatus status;
			status.label = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{}).value_or(key);
			status.active = IsActive(*device);
			if (const auto it = rated_watts.find(key); it != rated_watts.end())
			{
				status.rated_watts = it->second;
			}
			status.key = std::move(key);
			result.push_back(std::move(status));
		}
		return result;
	}

	std::vector<EnergyService::DayTotal> EnergyService::Days(const std::string& from, const std::string& to)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EnergyService::Days", std::source_location::current());

		std::vector<DayTotal> result;
		if (!m_IsRunning)
		{
			return result;
		}

		Tick();

		const std::int64_t now = m_Clock();
		const bool has_tariff = m_PreferencesHub->Energy.HasTariff();

		{
			// A day appears when either table has it: a day with every device off has
			// coverage but no energy.
			History::SqliteStmt stmt(*m_Db,
				"SELECT days.day, COALESCE(c.observed_seconds, 0) "
				"FROM (SELECT day FROM energy_coverage UNION SELECT day FROM energy_daily) AS days "
				"LEFT JOIN energy_coverage c ON c.day = days.day "
				"WHERE days.day >= ? AND days.day <= ? ORDER BY days.day");
			stmt.Bind(1, from);
			stmt.Bind(2, to);
			while (stmt.Step())
			{
				DayTotal day;
				day.date = stmt.ColumnText(0);
				day.cost = has_tariff ? std::optional<double>(0.0) : std::nullopt;
				day.observed_seconds = stmt.ColumnInt64(1);

				const std::tm date = ParseDate(day.date);
				const std::int64_t elapsed = std::min(now, LocalMidnight(date, 1)) - LocalMidnight(date, 0);
				day.complete = (day.observed_seconds + COMPLETE_TOLERANCE_SECONDS) >= elapsed;
				result.push_back(std::move(day));
			}
		}

		History::SqliteStmt stmt(*m_Db,
			"SELECT day, device, label, kwh, cost, runtime_seconds, priced FROM energy_daily "
			"WHERE day >= ? AND day <= ? ORDER BY day, kwh DESC, device");
		stmt.Bind(1, from);
		stmt.Bind(2, to);

		auto day = result.begin();
		while (stmt.Step())
		{
			const std::string date = stmt.ColumnText(0);
			while (day->date != date)
			{
				++day;
			}

			DeviceTotal device{ stmt.ColumnText(1), stmt.ColumnText(2), stmt.ColumnDouble(3), std::nullopt, stmt.ColumnInt64(5) };
			if (has_tariff && stmt.ColumnInt64(6) != 0)
			{
				device.cost = stmt.ColumnDouble(4);
				day->cost = day->cost.value_or(0.0) + device.cost.value();
			}
			day->kwh += device.kwh;
			day->devices.push_back(std::move(device));
		}

		// Energy that was used before there was a tariff has no cost, which is not the
		// same as a cost of zero.
		for (auto& total : result)
		{
			if (!total.devices.empty() && std::ranges::none_of(total.devices, [](const DeviceTotal& device) { return device.cost.has_value(); }))
			{
				total.cost.reset();
			}
		}
		return result;
	}

	std::string EnergyService::LocalDate(int days_ago) const
	{
		return FormatDate(LocalTime(LocalMidnight(LocalTime(m_Clock()), -days_ago)));
	}

	std::uint64_t EnergyService::MessageCount() const
	{
		std::uint64_t total = 0;
		for (const auto& entry : m_StatisticsHub->MessageCounts)
		{
			total += entry.second.Count();
		}
		return total;
	}

	void EnergyService::ScheduleTick()
	{
		m_Timer.expires_after(std::chrono::seconds(TICK_SECONDS));
		m_Timer.async_wait([this](const boost::system::error_code& ec)
		{
			if (ec || !m_IsRunning) { return; }
			Tick();
			ScheduleTick();
		});
	}

}
// namespace AqualinkAutomate::Energy
