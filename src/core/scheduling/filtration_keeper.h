#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/uuid/uuid.hpp>

#include "interfaces/icommanddispatcher.h"
#include "scheduling/controller_schedule.h"

namespace AqualinkAutomate::Kernel { class AuxillaryDevice; class DataHub; class HubLocator; }

namespace AqualinkAutomate::Scheduling
{
	class SchedulerService;

	//=========================================================================
	// FiltrationKeeper -- keeps the filter pump on for the full time of a filtration run.
	//
	// A filtration run is a filter pump program of the controller that the user marked as such. With a
	// heater enabled, the panel can stop the pump before its program ends: when the water has the set
	// temperature, when the program of a heater ends, or after a check of the water temperature.
	// Recorded on an RS-8 Combo REV T, 20 to 30 December 2026: a 4-hour program gave as little as
	// 1 hour 35 minutes. This class then switches the pump on again.
	//
	// The controller starts the run, not the app: the pump must have been on in the run before the app
	// switches it on again. The app also does not oppose a person. Only a stop that agrees with one of
	// the causes above counts as a stop by the panel. After any other stop the pump stays off until the
	// next run.
	//
	// Lives on the single application thread -- unsynchronised by design.
	//=========================================================================
	class FiltrationKeeper
	{
	public:
		using SystemTime = std::chrono::system_clock::time_point;
		using SteadyTime = std::chrono::steady_clock::time_point;

		// Time for the panel to finish what it does before the pump starts again.
		static constexpr std::chrono::seconds RESTART_DELAY{ 60 };
		static constexpr std::chrono::seconds BUSY_RETRY_INTERVAL{ 5 };
		// A command that has no effect is sent again after this time.
		static constexpr std::chrono::minutes NO_EFFECT_TIMEOUT{ 2 };
		static constexpr int MAX_COMMANDS_PER_RUN{ 6 };
		// The clock of the panel can be some minutes wrong, so the program can end before the app thinks so.
		static constexpr std::chrono::minutes END_MARGIN{ 10 };
		static constexpr std::chrono::minutes PROGRAM_TIME_TOLERANCE{ 10 };
		// How long before the stop the cause can be.
		static constexpr std::chrono::seconds ACTIVITY_LIMIT{ 90 };
		static constexpr std::chrono::minutes HEATER_CHANGE_LIMIT{ 3 };
		static constexpr std::chrono::minutes HEATER_PROGRAM_LIMIT{ 10 };

		enum class Status : std::uint8_t
		{
			Idle,           // no filtration run at this time
			Running,        // the pump is on, or the controller did not start it yet
			Restarting,     // the panel stopped the pump, and the app switches it on again
			SwitchedOff,    // somebody switched the pump off, so it stays off until the next run
			GaveUp,         // the pump does not stay on
		};

		FiltrationKeeper(Kernel::HubLocator& hub_locator, std::shared_ptr<ControllerScheduleStore> store, std::shared_ptr<SchedulerService> service);

		// Follow the pump and the heaters. Call it every second.
		void Update(SystemTime now = std::chrono::system_clock::now(), SteadyTime steady_now = std::chrono::steady_clock::now());

		Status CurrentStatus() const;
		int Restarts() const { return m_Run.has_value() ? m_Run->restarts : 0; }

		// The id, in the list of the controller, of the program that the status is about. Empty if there is none.
		std::string ProgramId() const { return m_Run.has_value() ? m_Run->program.id : std::string{}; }

		// The names of the filter pumps, whose programs can be filtration runs.
		std::vector<std::string> PumpNames() const;

	private:
		struct Run
		{
			ControllerSchedule program;
			SystemTime end;
			Status status{ Status::Running };
			std::optional<SteadyTime> next_command_at;
			std::optional<SteadyTime> restarted_at;
			int commands{ 0 };
			int restarts{ 0 };
		};

		std::shared_ptr<Kernel::AuxillaryDevice> PumpOf(const ControllerSchedule& program) const;
		std::optional<Run> FindRun(SystemTime now) const;
		void FollowHeaters(SystemTime now, SteadyTime steady_now);
		bool IsStopByPanel(SteadyTime steady_now) const;
		void OnPumpStopped(SystemTime now, SteadyTime steady_now);
		void Restart(SteadyTime steady_now);
		void FinishRun(SystemTime now, SteadyTime steady_now);
		Interfaces::ICommandDispatcher::CommandResult SwitchPump(const Kernel::AuxillaryDevice& pump, bool is_on) const;

	private:
		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::shared_ptr<Interfaces::ICommandDispatcher> m_Dispatcher;
		std::shared_ptr<ControllerScheduleStore> m_Store;
		std::shared_ptr<SchedulerService> m_Service;

		std::optional<Run> m_Run;
		std::optional<Run> m_ToFinish;                             // ended, but the app switched its pump on
		SystemTime m_FinishAfter{};

		std::optional<bool> m_IsPumpOn;                            // nullopt: not known, so the next state is not a change
		std::optional<SteadyTime> m_PumpOnSince;
		std::map<boost::uuids::uuid, bool> m_EnabledHeaters;       // pool and solar heat, not spa heat
		std::optional<SteadyTime> m_HeaterProgramAt;               // a heater changed at the time of one of its programs
		std::optional<SteadyTime> m_PanelActivityAt;               // a cooldown or a temperature check was in progress
	};

	std::string_view FiltrationStatusToString(FiltrationKeeper::Status status);

}
// namespace AqualinkAutomate::Scheduling
