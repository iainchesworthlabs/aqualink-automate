#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/signals2.hpp>

#include <nlohmann/json.hpp>

#include "options/options_scheduling_options.h"
#include "scheduling/controller_schedule.h"
#include "scheduling/run_result.h"
#include "scheduling/schedule.h"

namespace AqualinkAutomate::Kernel { class CommandTracker; class DataHub; class HubLocator; class PreferencesHub; }

namespace AqualinkAutomate::Scheduling
{

	//=========================================================================
	// SchedulerService — a clock-driven engine that fires existing dispatcher
	// commands at local wall-clock times.
	//
	// A one-minute asio timer recomputes the current LOCAL minute on each tick
	// and fires every enabled schedule whose day-of-week + HH:MM match the minute
	// just entered.  Recomputing from local time each tick makes DST handling
	// automatic (a skipped spring-forward minute simply never fires; an ambiguous
	// fall-back minute fires once).  A per-schedule last-fired-minute guard
	// prevents a double fire within the same minute.  Service and time-out mode
	// suppress firing.  The clock is injectable for deterministic tests.
	//
	// A one-off schedule runs up to ONCE_GRACE_PERIOD late (the app may have been
	// restarting) and is disabled when it runs or is missed.  Sunrise and sunset are
	// calculated from the location in the preferences; without one, sun schedules
	// never come due.
	//
	// A threshold schedule runs when its reading crosses the value and stays past it for
	// the hold time, and not again until the reading has gone back by the margin.  The
	// first reading after a start or an edit only sets the state: a value that is already
	// past the threshold does not run the schedule.
	//
	// A schedule with conditions runs only if all of them are met when it comes due.  A
	// reading that is missing or stale counts as not met.
	//
	// A scene sends its actions in order.  Each one waits until the controller has taken
	// the one before, and the scene stops at the first that is refused.
	//
	// "Taken" does not mean that the equipment has changed state.  The command tracker
	// reports that later, and the result of the run is then updated.  A result never
	// causes a retry: a repeated toggle would undo the first.
	//
	// When every capable controller is busy the command is retried until
	// BUSY_RETRY_WINDOW has elapsed.  A retry is dropped if the schedule is edited,
	// disabled or deleted, if the panel leaves normal mode, if a condition is
	// no longer met, or if a later schedule commands the same equipment.
	//
	// A button action identifies its device by id; the label is for people. A schedule that
	// has only a label gets the id of the device with that label, but not before the app has
	// run for EQUIPMENT_SETTLE_TIME: until the panel has listed its auxiliaries, a label that
	// several of them have can look unique. A label that is not unique runs nothing.
	//
	// Schedules persist as a JSON array at --schedules-file (atomic
	// write-temp-then-rename); empty path => scheduler disabled.  Entries this
	// version cannot read are kept and written back unchanged.
	//=========================================================================
	class SchedulerService
	{
	public:
		using ClockFn = std::function<std::chrono::system_clock::time_point()>;

		static constexpr std::chrono::seconds TICK_INTERVAL{ 30 };
		static constexpr std::chrono::seconds BUSY_RETRY_INTERVAL{ 5 };
		static constexpr std::chrono::minutes BUSY_RETRY_WINDOW{ 5 };
		static constexpr std::chrono::minutes ONCE_GRACE_PERIOD{ 10 };
		static constexpr std::chrono::minutes EQUIPMENT_SETTLE_TIME{ 15 };

		SchedulerService(boost::asio::io_context& io_context, Kernel::HubLocator& hub_locator, const Options::Scheduling::SchedulingSettings& settings);
		~SchedulerService();

		SchedulerService(const SchedulerService&) = delete;
		SchedulerService& operator=(const SchedulerService&) = delete;

		void Start();   // load schedules + start the per-minute timer
		void Stop();

		// CRUD (used by the routes). Mutations persist to disk.
		std::vector<Schedule> List() const;
		std::optional<Schedule> Get(std::string_view uuid) const;
		Schedule Create(Schedule schedule);              // assigns a uuid
		// Add two schedules together. Returns false, and adds neither, unless both reached the disk.
		bool CreatePair(Schedule& first, Schedule& second);
		bool Replace(std::string_view uuid, Schedule schedule);
		bool Remove(const std::string& uuid);

		// Filtration runs: the controller programs of a filter pump that the user marked. A controller
		// gives its programs no identity, so a mark names the program by its fields.
		bool IsFiltrationRun(const ControllerSchedule& program) const;
		// Returns false if the change did not reach the disk.
		bool SetFiltrationRun(const ControllerSchedule& program, bool is_filtration_run);

		// The outcome of the schedule's most recent run, if it has ever come due.
		std::optional<RunResult> LastResult(std::string_view uuid) const;

		// When the schedule next comes due, rounded down to the minute. std::nullopt if
		// it is disabled, in the past, has no days, or needs a location that is not set.
		std::optional<std::chrono::system_clock::time_point> NextRun(const Schedule& schedule) const;

		// True for a one-off schedule whose minute has already passed.
		bool IsInThePast(const Schedule& schedule) const;

		// The file JSON shape: the schedule plus its "last_result" (when any).
		nlohmann::json DescribeForFile(const Schedule& schedule) const;

		// The API JSON shape: as above plus "next_run_local", the server's local time as
		// "YYYY-MM-DDTHH:MM" or null.
		nlohmann::json Describe(const Schedule& schedule) const;

		// Engine tick (public for tests). Retries commands that found the controllers
		// busy, then fires the not-yet-fired schedules due in the current local minute.
		void Tick();

		void SetClock(ClockFn clock) { m_Clock = std::move(clock); }

		// Decompose a time_point into the local (weekday Mon=0..Sun=6, hour,
		// minute) and a unique-per-minute key. Exposed so tests can align a
		// schedule to an injected clock without depending on the host timezone.
		struct LocalMinute { int weekday{ 0 }; int hour{ 0 }; int minute{ 0 }; std::int64_t key{ 0 }; };
		static LocalMinute DecomposeLocal(std::chrono::system_clock::time_point tp);

	private:
		void Load();
		bool Save() const;   // true once the file holds the current schedules
		void ScheduleTick();
		void AssignTargetIds(std::chrono::system_clock::time_point now);
		Schedule WithPresentLabels(Schedule schedule) const;
		bool IsDue(const Schedule& schedule, std::chrono::system_clock::time_point now) const;
		void TickOnce(Schedule& schedule, std::chrono::system_clock::time_point now);
		std::vector<std::chrono::system_clock::time_point> SunRunsNear(const Schedule& schedule, std::chrono::system_clock::time_point around, int days_ahead) const;
		bool TickThreshold(const Schedule& schedule, std::chrono::system_clock::time_point now);
		void Fire(const Schedule& schedule);
		std::optional<std::string> UnmetCondition(const Schedule& schedule) const;
		void RetryBusy();
		void SupersedeRetries(const Schedule& schedule);
		struct PendingRun
		{
			std::chrono::system_clock::time_point deadline;   // stop retrying after this
			std::size_t next_action{ 0 };                     // the action the controllers were too busy for
			std::vector<std::string> command_ids{};           // the actions taken so far, in order
		};

		void Attempt(const Schedule& schedule, PendingRun run);
		Interfaces::ICommandDispatcher::CommandResult Dispatch(const Action& action) const;
		void SettleRun(const std::string& uuid);
		void Record(const Schedule& schedule, RunStatus status, std::string reason = {}, std::size_t action_index = 0);

	private:
		Options::Scheduling::SchedulingSettings m_Settings;
		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::shared_ptr<Kernel::PreferencesHub> m_PreferencesHub;
		std::shared_ptr<Interfaces::ICommandDispatcher> m_Dispatcher;
		std::shared_ptr<Kernel::CommandTracker> m_CommandTracker;

		std::vector<Schedule> m_Schedules;
		std::map<std::string, std::int64_t, std::less<>> m_LastFiredMinute;  // uuid -> minute key
		std::map<std::string, PendingRun, std::less<>> m_BusyRetries;        // uuid -> what is left to do
		std::map<std::string, std::vector<std::string>, std::less<>> m_AcceptedRuns;  // uuid -> command ids whose results are awaited
		std::map<std::string, RunResult, std::less<>> m_LastResults;         // uuid -> latest outcome
		std::vector<ControllerSchedule> m_FiltrationRuns;
		std::vector<nlohmann::json> m_UnreadableEntries;                     // preserved verbatim across saves

		// Whether a threshold schedule can run at its next crossing. No entry: no reading yet.
		struct ThresholdState
		{
			bool armed{ false };
			std::optional<std::chrono::system_clock::time_point> met_since;   // set while armed and met
		};
		std::map<std::string, ThresholdState, std::less<>> m_Thresholds;     // uuid -> state

		ClockFn m_Clock;
		std::optional<std::chrono::system_clock::time_point> m_FirstTick;
		bool m_Running{ false };
		boost::asio::steady_timer m_Timer;
		boost::signals2::scoped_connection m_CommandFinishedConnection;
	};

}
// namespace AqualinkAutomate::Scheduling
