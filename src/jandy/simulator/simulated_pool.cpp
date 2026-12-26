#include <algorithm>
#include <cmath>
#include <numbers>

#include "simulator/simulated_pool.h"

namespace AqualinkAutomate::Simulator
{

	namespace
	{
		constexpr double POOL_HEATING_PER_SECOND{ 1.0 / 60.0 };
		constexpr double SPA_HEATING_PER_SECOND{ 1.0 / 8.0 };
		constexpr double COOLING_PER_SECOND{ 1.0 / 7200.0 };   // for each degree above the air
		constexpr double RESTART_BELOW_SETPOINT{ 0.5 };

		constexpr double MEAN_AIR_TEMPERATURE{ 22.0 };
		constexpr double AIR_TEMPERATURE_SWING{ 5.0 };
		constexpr double WARMEST_HOUR{ 15.0 };

		constexpr int BOOST_OUTPUT{ 101 };
		constexpr int MINUTES_PER_HOUR{ 60 };

		constexpr std::size_t Index(Equipment equipment)
		{
			return static_cast<std::size_t>(equipment);
		}

		bool RunsOn(const Program& program, int week_day)
		{
			static constexpr std::array<std::string_view, 7> DAYS{ "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
			const bool is_weekend = (0 == week_day) || (6 == week_day);

			return ("All Days" == program.Days)
				|| (("Weekends" == program.Days) && is_weekend)
				|| (("Weekdays" == program.Days) && !is_weekend)
				|| (DAYS[static_cast<std::size_t>(week_day)] == program.Days);
		}
	}
	// unnamed namespace

	SimulatedPool::SimulatedPool()
	{
		m_IsOn[Index(Equipment::FilterPump)] = true;
		m_IsOn[Index(Equipment::PoolHeat)] = true;
		m_IsOn[Index(Equipment::Aux4)] = true;

		m_Programs[Index(Equipment::FilterPump)] = { { .On = 8 * 60, .Off = 16 * 60 } };
		m_Programs[Index(Equipment::Aux2)] = { { .On = (19 * 60) + 30, .Off = 23 * 60 } };
		m_Programs[Index(Equipment::Aux4)] = { { .On = 10 * 60, .Off = 14 * 60, .Days = "Weekends" } };

		m_SpaSwitchButtons = {
			{ { 1, 1 }, "Spa" }, { { 1, 2 }, "Spa Heat" }, { { 1, 3 }, "Spa Jets" }, { { 1, 4 }, "Air Blower" },
			{ { 2, 1 }, "Pool Light" }, { { 2, 2 }, "Spillway" }, { { 2, 3 }, "Swim Jet" }, { { 2, 4 }, "All OFF" }
		};
		m_SpaLinkButtons = { 1, 3, 5, 7, 8, 9, 10, 6 };
	}

	void SimulatedPool::Advance(std::chrono::duration<double> elapsed, const std::tm& local_time)
	{
		m_LocalTime = local_time;

		const double hour = local_time.tm_hour + (static_cast<double>(local_time.tm_min) / MINUTES_PER_HOUR);
		m_AirTemperature = MEAN_AIR_TEMPERATURE + (AIR_TEMPERATURE_SWING * std::cos((hour - WARMEST_HOUR) * std::numbers::pi / 12.0));

		const bool is_spa = IsOn(Equipment::Spa);
		const auto heater = is_spa ? Equipment::SpaHeat : Equipment::PoolHeat;
		const double setpoint = Setpoint(heater);
		auto& water = ActiveWater();

		m_IsHeating = IsOn(Equipment::FilterPump) && IsOn(heater) && (water < (setpoint - (m_IsHeating ? 0.0 : RESTART_BELOW_SETPOINT)));

		for (auto* body : { &m_PoolTemperature, &m_SpaTemperature })
		{
			*body += (m_AirTemperature - *body) * COOLING_PER_SECOND * elapsed.count();
		}
		if (m_IsHeating)
		{
			water = std::min(setpoint, water + ((is_spa ? SPA_HEATING_PER_SECOND : POOL_HEATING_PER_SECOND) * elapsed.count()));
		}

		m_BoostRemaining = std::max(m_BoostRemaining - elapsed, std::chrono::duration<double>{ 0.0 });

		RunPrograms(local_time);
	}

	void SimulatedPool::RunPrograms(const std::tm& local_time)
	{
		const int minute = (local_time.tm_hour * MINUTES_PER_HOUR) + local_time.tm_min;
		const bool is_first = (-1 == m_LastProgramMinute);
		if (minute == std::exchange(m_LastProgramMinute, minute) || is_first)
		{
			return;
		}

		for (std::size_t i = 0; i < EQUIPMENT_COUNT; ++i)
		{
			for (const auto& program : m_Programs[i])
			{
				if ((program.On == program.Off) || !RunsOn(program, local_time.tm_wday))
				{
					continue;
				}
				if (minute == program.On) { Switch(static_cast<Equipment>(i), true); }
				if (minute == program.Off) { Switch(static_cast<Equipment>(i), false); }
			}
		}
	}

	std::string_view SimulatedPool::Name(Equipment equipment)
	{
		static constexpr std::array<std::string_view, EQUIPMENT_COUNT> NAMES{
			"Filter Pump", "Spa", "Pool Heat", "Spa Heat",
			"Spa Jets", "Pool Light", "Air Blower", "Spillway", "Swim Jet", "Garden Light", "Fountain"
		};
		return NAMES[Index(equipment)];
	}

	bool SimulatedPool::IsOn(Equipment equipment) const
	{
		return m_IsOn[Index(equipment)];
	}

	void SimulatedPool::Switch(Equipment equipment, bool on)
	{
		m_IsOn[Index(equipment)] = on;

		// The spa needs the pump, and stops with it.
		if ((Equipment::Spa == equipment) && on)
		{
			m_IsOn[Index(Equipment::FilterPump)] = true;
		}
		if ((Equipment::FilterPump == equipment) && !on)
		{
			m_IsOn[Index(Equipment::Spa)] = false;
		}
	}

	void SimulatedPool::AllOff()
	{
		m_IsOn.fill(false);
	}

	HeaterState SimulatedPool::Heater(Equipment heater) const
	{
		if (!IsOn(heater))
		{
			return HeaterState::Off;
		}

		const bool heats_active_water = ((Equipment::SpaHeat == heater) == IsOn(Equipment::Spa));
		return (m_IsHeating && IsOn(Equipment::FilterPump) && heats_active_water) ? HeaterState::Heating : HeaterState::Enabled;
	}

	double& SimulatedPool::ActiveWater()
	{
		return IsOn(Equipment::Spa) ? m_SpaTemperature : m_PoolTemperature;
	}

	std::optional<int> SimulatedPool::WaterTemperature() const
	{
		if (!IsOn(Equipment::FilterPump))
		{
			return std::nullopt;
		}
		return static_cast<int>(std::lround(IsOn(Equipment::Spa) ? m_SpaTemperature : m_PoolTemperature));
	}

	int SimulatedPool::AirTemperature() const
	{
		return static_cast<int>(std::lround(m_AirTemperature));
	}

	int SimulatedPool::Setpoint(Equipment heater) const
	{
		return (Equipment::SpaHeat == heater) ? m_SpaSetpoint : m_PoolSetpoint;
	}

	int& SimulatedPool::Setpoint(Equipment heater)
	{
		return (Equipment::SpaHeat == heater) ? m_SpaSetpoint : m_PoolSetpoint;
	}

	int& SimulatedPool::ChlorinatorPercent(Equipment body)
	{
		return (Equipment::Spa == body) ? m_SpaChlorinatorPercent : m_PoolChlorinatorPercent;
	}

	int SimulatedPool::ChlorinatorOutput() const
	{
		if (!IsOn(Equipment::FilterPump))
		{
			return 0;
		}
		if (BoostRemaining().has_value())
		{
			return BOOST_OUTPUT;
		}
		return IsOn(Equipment::Spa) ? m_SpaChlorinatorPercent : m_PoolChlorinatorPercent;
	}

	std::optional<std::chrono::seconds> SimulatedPool::BoostRemaining() const
	{
		if (m_BoostRemaining.count() <= 0.0)
		{
			return std::nullopt;
		}
		return std::chrono::ceil<std::chrono::seconds>(m_BoostRemaining);
	}

	void SimulatedPool::Boost(bool start)
	{
		m_BoostRemaining = start ? std::chrono::duration<double>{ BOOST_DURATION } : std::chrono::duration<double>{ 0.0 };
	}

	std::vector<Program>& SimulatedPool::Programs(Equipment equipment)
	{
		return m_Programs[Index(equipment)];
	}

	std::map<std::pair<int, int>, std::string>& SimulatedPool::SpaSwitchButtons()
	{
		return m_SpaSwitchButtons;
	}

	const std::vector<std::string>& SimulatedPool::SpaLinkFunctions()
	{
		static const std::vector<std::string> FUNCTIONS{
			"Filter Pump", "Spa", "Pool Heat", "Spa Heat", "Solar Heat", "Spa Jets", "Air Blower", "Swim Jet", "Swim Jet", "Swim Jet",
			"Pool Light", "Spillway", "Spa Mode", "Clean Mode", "All OFF"
		};
		return FUNCTIONS;
	}

	std::array<std::size_t, SimulatedPool::SPA_LINK_BUTTON_COUNT>& SimulatedPool::SpaLinkButtons()
	{
		return m_SpaLinkButtons;
	}

	const std::tm& SimulatedPool::LocalTime() const
	{
		return m_LocalTime;
	}

}
// namespace AqualinkAutomate::Simulator
