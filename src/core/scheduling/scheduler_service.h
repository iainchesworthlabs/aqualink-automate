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

#include <nlohmann/json.hpp>

#include "options/options_scheduling_options.h"
#include "scheduling/run_result.h"
#include "scheduling/schedule.h"

namespace AqualinkAutomate::Kernel { class DataHub; class HubLocator; }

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
	// When every capable controller is busy the command is retried until
	// BUSY_RETRY_WINDOW has elapsed.  A retry is dropped if the schedule is edited,
	// disabled or deleted, if the panel leaves normal mode, or if a later schedule
	// commands the same equipment.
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
		bool Replace(std::string_view uuid, Schedule schedule);
		bool Remove(const std::string& uuid);

		// The outcome of the schedule's most recent run, if it has ever come due.
		std::optional<RunResult> LastResult(std::string_view uuid) const;

		// The API/file JSON shape: the schedule plus its "last_result" (when any).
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
		void Save() const;
		void ScheduleTick();
		void Fire(const Schedule& schedule);
		void RetryBusy();
		void SupersedeRetries(const Schedule& schedule);
		void Attempt(const Schedule& schedule, std::chrono::system_clock::time_point deadline);
		Interfaces::ICommandDispatcher::CommandResult Dispatch(const Action& action) const;
		void Record(const Schedule& schedule, RunStatus status, std::string reason = {});

	private:
		Options::Scheduling::SchedulingSettings m_Settings;
		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::shared_ptr<Interfaces::ICommandDispatcher> m_Dispatcher;

		std::vector<Schedule> m_Schedules;
		std::map<std::string, std::int64_t, std::less<>> m_LastFiredMinute;  // uuid -> minute key
		std::map<std::string, std::chrono::system_clock::time_point, std::less<>> m_BusyRetries;  // uuid -> retry deadline
		std::map<std::string, RunResult, std::less<>> m_LastResults;         // uuid -> latest outcome
		std::vector<nlohmann::json> m_UnreadableEntries;                     // preserved verbatim across saves

		ClockFn m_Clock;
		bool m_Running{ false };
		boost::asio::steady_timer m_Timer;
	};

}
// namespace AqualinkAutomate::Scheduling
