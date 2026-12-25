#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/signals2.hpp>

#include "options/options_history_options.h"

namespace AqualinkAutomate::Kernel
{
	class AuxillaryDevice;
	class DataHub;
	class DataHub_ConfigEvent;
	class EnergyHub;
	class HubLocator;
	class PreferencesHub;
	class StatisticsHub;
}

namespace AqualinkAutomate::History { class SqliteDb; }

namespace AqualinkAutomate::Energy
{

	// The name under which a device's rated wattage and energy are stored: the hardware id
	// for an aux ("Aux5"), so renaming it on the panel keeps its record, otherwise the
	// panel label ("Filter Pump"). Empty when the device has neither.
	std::string DeviceKey(const Kernel::AuxillaryDevice& device);

	//=========================================================================
	// EnergyService — energy and cost from run time.
	//
	// The panel reports only on/off, so energy is the time a device is on
	// multiplied by the rated wattage the user entered. Time is accounted on a
	// timer and at each device state change, using the states that held during
	// the interval that just ended.
	//
	// Time the app did not observe is never guessed. An interval is dropped when
	// the app was suspended or the bus was silent, and does not count towards
	// the day's observed time, so a day with missing data is reported as
	// incomplete rather than as low usage.
	//
	// Daily totals live in their own tables of the history database. They are
	// not samples, so the history retention purge does not touch them. Cost is
	// stored per day, so a new tariff does not rewrite earlier days.
	//
	// Without a history database the same tables are kept in memory, so the
	// totals start again from zero each time the app starts.
	//=========================================================================
	class EnergyService
	{
	public:
		using ClockFn = std::function<std::int64_t()>;   // unix seconds (UTC)

		EnergyService(boost::asio::io_context& io_context, Kernel::HubLocator& hub_locator, const Options::History::HistorySettings& settings);
		~EnergyService();

		EnergyService(const EnergyService&) = delete;
		EnergyService& operator=(const EnergyService&) = delete;

		// Open the database, create the tables and begin accounting. Throws on a
		// fatal database error.
		void Start();
		void Stop();

		struct DeviceStatus
		{
			std::string key;
			std::string label;
			std::optional<double> rated_watts;
			std::optional<bool> active;   // empty when the state is not known
		};

		struct DeviceTotal
		{
			std::string key;
			std::string label;
			double kwh{ 0.0 };
			std::optional<double> cost;   // empty when there was no tariff
			std::int64_t runtime_seconds{ 0 };
		};

		struct DayTotal
		{
			std::string date;             // local date, YYYY-MM-DD
			double kwh{ 0.0 };
			std::optional<double> cost;   // empty when energy was used but none of it had a price
			std::int64_t observed_seconds{ 0 };
			bool complete{ false };
			std::vector<DeviceTotal> devices;
		};

		struct LiveTotals
		{
			bool enabled{ false };
			bool stored{ false };               // false when the totals last only until the app stops
			std::string currency;
			double estimated_watts{ 0.0 };
			double total_kwh{ 0.0 };
			std::optional<double> total_cost;   // empty when there is no tariff
		};

		LiveTotals Live() const;

		// Every known device, whether or not it has a rated wattage.
		std::vector<DeviceStatus> Devices() const;

		// Days from `from` to `to` inclusive (local YYYY-MM-DD), oldest first. A day
		// with nothing recorded is omitted.
		std::vector<DayTotal> Days(const std::string& from, const std::string& to);

		// Local date `days_ago` days before today.
		std::string LocalDate(int days_ago = 0) const;

		// Account for the time since the last call and write it to the database.
		// Public for tests.
		void Tick();

		void SetClock(ClockFn clock) { m_Clock = std::move(clock); }

	private:
		struct Running
		{
			std::string key;
			std::string label;
			double watts{ 0.0 };
		};

		void Advance();
		void Record(std::int64_t now, std::int64_t seconds);
		void Snapshot();
		void AddPricedColumn();
		void LoadTotals();
		void PublishAvailability();
		void OnConfigEvent(const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event);
		std::uint64_t MessageCount() const;
		void ScheduleTick();

	private:
		Options::History::HistorySettings m_Settings;
		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::shared_ptr<Kernel::EnergyHub> m_EnergyHub;
		std::shared_ptr<Kernel::PreferencesHub> m_PreferencesHub;
		std::shared_ptr<Kernel::StatisticsHub> m_StatisticsHub;

		std::unique_ptr<History::SqliteDb> m_Db;
		ClockFn m_Clock;
		bool m_IsRunning{ false };
		boost::asio::steady_timer m_Timer;

		// State that held since m_LastTs.
		std::vector<Running> m_RunningDevices;
		bool m_AllStatesKnown{ false };
		std::int64_t m_LastTs{ 0 };
		std::uint64_t m_LastMessageCount{ 0 };

		boost::signals2::scoped_connection m_ConfigConn;
		boost::signals2::scoped_connection m_SettingsConn;

		static constexpr int TICK_SECONDS = 30;

		// A longer interval than this means that the app was suspended or the clock
		// moved, so the device states during it are not known.
		static constexpr std::int64_t MAX_INTERVAL_SECONDS = 120;

		// A day counts as complete when no more than this much of it is unobserved.
		static constexpr std::int64_t COMPLETE_TOLERANCE_SECONDS = 300;
	};

}
// namespace AqualinkAutomate::Energy
