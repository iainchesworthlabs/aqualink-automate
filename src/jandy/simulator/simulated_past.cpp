#include <array>
#include <concepts>
#include <ctime>
#include <format>
#include <map>
#include <string_view>
#include <utility>

#include <boost/uuid/uuid.hpp>
#include <boost/uuid/uuid_io.hpp>

#include "auxillaries/jandy_auxillary_id.h"
#include "history/sqlite_db.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "platform/safe_ctime.h"
#include "simulator/simulated_past.h"
#include "simulator/simulated_pool.h"

namespace AqualinkAutomate::Simulator
{

	namespace
	{
		constexpr std::chrono::seconds STEP{ std::chrono::minutes{ 1 } };
		constexpr std::int64_t SECONDS_BETWEEN_READINGS{ 300 };

		constexpr int SATURDAY{ 6 };
		constexpr int SPA_EVENING_START_HOUR{ 18 };
		constexpr int SPA_EVENING_END_HOUR{ 20 };

		constexpr double WATT_SECONDS_PER_KWH{ 3600.0 * 1000.0 };

		constexpr std::array ALL_EQUIPMENT{
			Equipment::FilterPump, Equipment::Spa, Equipment::PoolHeat, Equipment::SpaHeat,
			Equipment::Aux1, Equipment::Aux2, Equipment::Aux3, Equipment::Aux4, Equipment::Aux5, Equipment::Aux6, Equipment::Aux7
		};

		std::tm LocalTime(std::int64_t ts)
		{
			std::tm local_time{};
			(void)Platform::SafeLocalTime(local_time, static_cast<std::time_t>(ts));
			return local_time;
		}

		void HoldSpaEvening(SimulatedPool& pool, const std::tm& local_time)
		{
			if ((SATURDAY != local_time.tm_wday) || (0 != local_time.tm_min))
			{
				return;
			}

			const bool starts = (SPA_EVENING_START_HOUR == local_time.tm_hour);
			if (starts || (SPA_EVENING_END_HOUR == local_time.tm_hour))
			{
				for (const auto equipment : { Equipment::FilterPump, Equipment::Spa, Equipment::SpaHeat, Equipment::Aux1 })
				{
					pool.Switch(equipment, starts);
				}
			}
		}

		void ReplayPast(std::int64_t now, const std::invocable<const SimulatedPool&, std::int64_t> auto& visit)
		{
			SimulatedPool pool;

			const std::int64_t start = now - std::chrono::seconds{ SIMULATED_PAST }.count();
			for (std::int64_t ts = start - (start % STEP.count()); ts < now; ts += STEP.count())
			{
				const auto local_time = LocalTime(ts);
				pool.Advance(STEP, local_time);
				HoldSpaEvening(pool, local_time);
				visit(pool, ts);
			}
		}

		int AuxNumber(Equipment equipment)
		{
			return std::to_underlying(equipment) - std::to_underlying(Equipment::Aux1) + 1;
		}

		bool IsHeater(Equipment equipment)
		{
			return (Equipment::PoolHeat == equipment) || (Equipment::SpaHeat == equipment);
		}

		// The id that the application gives the equipment once it has found it on the bus.
		boost::uuids::uuid DeviceId(Equipment equipment)
		{
			using Kernel::AuxillaryTraitsTypes::AuxillaryTypes;

			if (equipment >= Equipment::Aux1)
			{
				return Auxillaries::AuxStableId(static_cast<Auxillaries::JandyAuxillaryIds>(std::to_underlying(Auxillaries::JandyAuxillaryIds::Aux_1) + AuxNumber(equipment) - 1));
			}
			return Kernel::AuxillaryDevice(IsHeater(equipment) ? AuxillaryTypes::Heater : AuxillaryTypes::Pump, SimulatedPool::Name(equipment)).Id();
		}

		// The key that the energy settings use for the equipment.
		std::string EnergyKey(Equipment equipment)
		{
			return (equipment >= Equipment::Aux1) ? std::format("Aux{}", AuxNumber(equipment)) : std::string{ SimulatedPool::Name(equipment) };
		}
	}
	// unnamed namespace

	void AddSimulatedPast(History::HistoryService& history, std::int64_t now)
	{
		if (!history.ListSeries().empty())
		{
			return;
		}

		std::int64_t past_time = now;
		history.SetClock([&past_time] { return past_time; });

		std::map<Equipment, bool> last_states;

		ReplayPast(now, [&](const SimulatedPool& pool, std::int64_t ts)
		{
			past_time = ts;

			if (0 == (ts % SECONDS_BETWEEN_READINGS))
			{
				history.RecordNumeric("temp/air", "C", pool.AirTemperature());
				history.RecordNumeric("chem/salt_ppm", "ppm", SimulatedPool::SALT_PPM);
				history.RecordNumeric("swg/percent", "%", pool.ChlorinatorOutput());
				if (const auto water = pool.WaterTemperature(); water.has_value())
				{
					history.RecordNumeric(pool.IsOn(Equipment::Spa) ? "temp/spa" : "temp/pool", "C", *water);
				}
			}

			for (const auto equipment : ALL_EQUIPMENT)
			{
				// The spa is a mode of the panel, not a device.
				if (Equipment::Spa == equipment) { continue; }

				const bool is_on = pool.IsOn(equipment);
				if (const auto [last, is_new] = last_states.try_emplace(equipment, is_on); is_new || (last->second != is_on))
				{
					last->second = is_on;
					history.RecordDeviceState(std::format("device/{}", boost::uuids::to_string(DeviceId(equipment))), std::string{ SimulatedPool::Name(equipment) }, is_on ? 1.0 : 0.0);
				}
			}
		});

		history.Flush();
		history.SetClock([] { return static_cast<std::int64_t>(std::time(nullptr)); });
		history.RollUp();
	}

	void AddSimulatedEnergyUse(const std::string& database, const Energy::EnergySettings& settings, std::int64_t now)
	{
		struct Use
		{
			std::string Label;
			double Kwh{ 0.0 };
			double Cost{ 0.0 };
			std::int64_t Seconds{ 0 };
		};

		std::map<std::pair<std::string, std::string>, Use> uses;   // by day and device
		std::map<std::string, std::int64_t> observed_seconds;      // by day

		ReplayPast(now, [&](const SimulatedPool& pool, std::int64_t ts)
		{
			const auto local_time = LocalTime(ts);
			const auto day = std::format("{:04}-{:02}-{:02}", local_time.tm_year + 1900, local_time.tm_mon + 1, local_time.tm_mday);
			const double rate = settings.RateAt((local_time.tm_wday + 6) % 7, (local_time.tm_hour * 60) + local_time.tm_min);

			observed_seconds[day] += STEP.count();

			for (const auto equipment : ALL_EQUIPMENT)
			{
				const auto watts = settings.rated_watts.find(EnergyKey(equipment));
				const bool is_active = IsHeater(equipment) ? (HeaterState::Heating == pool.Heater(equipment)) : pool.IsOn(equipment);
				if ((watts == settings.rated_watts.end()) || !is_active)
				{
					continue;
				}

				const double kwh = (watts->second * static_cast<double>(STEP.count())) / WATT_SECONDS_PER_KWH;
				auto& use = uses[{ day, watts->first }];
				use.Label = SimulatedPool::Name(equipment);
				use.Kwh += kwh;
				use.Cost += kwh * rate;
				use.Seconds += STEP.count();
			}
		});

		History::SqliteDb db(database);
		{
			History::SqliteStmt existing(db, "SELECT 1 FROM energy_daily LIMIT 1");
			if (existing.Step())
			{
				return;
			}
		}

		History::SqliteTransaction transaction(db);
		{
			History::SqliteStmt insert(db, "INSERT INTO energy_daily(day, device, label, kwh, cost, runtime_seconds, priced) VALUES(?, ?, ?, ?, ?, ?, ?)");
			for (const auto& [day_and_device, use] : uses)
			{
				insert.Reset();
				insert.Bind(1, day_and_device.first);
				insert.Bind(2, day_and_device.second);
				insert.Bind(3, use.Label);
				insert.Bind(4, use.Kwh);
				insert.Bind(5, use.Cost);
				insert.Bind(6, use.Seconds);
				insert.Bind(7, static_cast<std::int64_t>(settings.HasTariff() ? 1 : 0));
				insert.Step();
			}

			History::SqliteStmt insert_day(db, "INSERT INTO energy_coverage(day, observed_seconds) VALUES(?, ?)");
			for (const auto& [day, seconds] : observed_seconds)
			{
				insert_day.Reset();
				insert_day.Bind(1, day);
				insert_day.Bind(2, seconds);
				insert_day.Step();
			}
		}
		transaction.Commit();
	}

}
// namespace AqualinkAutomate::Simulator
