#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace AqualinkAutomate::Simulator
{

	// The equipment, in the order of the rows on the panel's Equipment ON/OFF page.
	enum class Equipment : std::uint8_t
	{
		FilterPump,
		Spa,
		PoolHeat,
		SpaHeat,
		Aux1,
		Aux2,
		Aux3,
		Aux4,
		Aux5,
		Aux6,
		Aux7
	};

	inline constexpr std::size_t EQUIPMENT_COUNT{ 11 };
	inline constexpr std::size_t AUX_COUNT{ 7 };

	enum class HeaterState { Off, Enabled, Heating };

	struct Program
	{
		int On{ 13 * 60 };                 // minutes after midnight
		int Off{ 13 * 60 };
		std::string Days{ "All Days" };

		bool operator==(const Program&) const = default;
	};

	/// The pool behind the simulated panel: a pool and spa that share a pump and a heater,
	/// a salt chlorinator and seven auxiliaries.  It only holds and changes values; it knows
	/// nothing about the serial bus.
	///
	/// Water heats much faster than in a real pool, so that a person sees the effect of a
	/// new setpoint.
	class SimulatedPool
	{
	public:
		static constexpr int MINIMUM_SETPOINT{ 1 };
		static constexpr int MAXIMUM_SETPOINT{ 40 };
		static constexpr int MAXIMUM_CHLORINATOR_PERCENT{ 100 };
		static constexpr int CHLORINATOR_STEP{ 5 };
		static constexpr int SALT_PPM{ 3200 };
		static constexpr std::chrono::hours BOOST_DURATION{ 24 };

		SimulatedPool();

		/// Move time on: heat or cool the water, run the panel's programs and count down a boost.
		void Advance(std::chrono::duration<double> elapsed, const std::tm& local_time);

		static std::string_view Name(Equipment equipment);
		bool IsOn(Equipment equipment) const;
		void Switch(Equipment equipment, bool on);
		void AllOff();

		/// The state of the pool heater or the spa heater.
		HeaterState Heater(Equipment heater) const;

		/// Water temperature at the sensor, which reads nothing while the pump is off.
		std::optional<int> WaterTemperature() const;
		int AirTemperature() const;

		int Setpoint(Equipment heater) const;
		int& Setpoint(Equipment heater);
		int& ChlorinatorPercent(Equipment body);

		/// What the chlorinator produces now: 0 without flow, and 101 during a boost.
		int ChlorinatorOutput() const;

		std::optional<std::chrono::seconds> BoostRemaining() const;
		void Boost(bool start);

		std::vector<Program>& Programs(Equipment equipment);

		/// The function of each button of the spa-side switch, by {switch, button}.
		std::map<std::pair<int, int>, std::string>& SpaSwitchButtons();

		static constexpr std::size_t SPA_LINK_BUTTON_COUNT{ 8 };

		/// The functions that the Spa Link menu offers. Three auxiliaries have the same label.
		static const std::vector<std::string>& SpaLinkFunctions();

		/// The function of each Spa Link button, as an index of SpaLinkFunctions().
		std::array<std::size_t, SPA_LINK_BUTTON_COUNT>& SpaLinkButtons();

		const std::tm& LocalTime() const;

	private:
		void RunPrograms(const std::tm& local_time);
		double& ActiveWater();

		std::array<bool, EQUIPMENT_COUNT> m_IsOn{};
		std::array<std::vector<Program>, EQUIPMENT_COUNT> m_Programs;
		std::map<std::pair<int, int>, std::string> m_SpaSwitchButtons;
		std::array<std::size_t, SPA_LINK_BUTTON_COUNT> m_SpaLinkButtons{};

		double m_PoolTemperature{ 26.6 };
		double m_SpaTemperature{ 34.2 };
		double m_AirTemperature{ 23.0 };
		int m_PoolSetpoint{ 28 };
		int m_SpaSetpoint{ 38 };
		int m_PoolChlorinatorPercent{ 45 };
		int m_SpaChlorinatorPercent{ 10 };
		bool m_IsHeating{ false };
		std::chrono::duration<double> m_BoostRemaining{ 0.0 };

		std::tm m_LocalTime{};
		int m_LastProgramMinute{ -1 };
	};

}
// namespace AqualinkAutomate::Simulator
