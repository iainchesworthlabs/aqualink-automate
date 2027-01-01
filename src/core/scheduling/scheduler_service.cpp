#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <source_location>
#include <sstream>
#include <system_error>
#include <utility>

#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include "interfaces/icommanddispatcher.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/circulation.h"
#include "kernel/command_tracker.h"
#include "kernel/data_hub.h"
#include "kernel/device_graph/device_names.h"
#include "kernel/hub_locator.h"
#include "kernel/preferences_hub.h"
#include "logging/logging.h"
#include "platform/safe_ctime.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "scheduling/local_time.h"
#include "scheduling/scheduler_service.h"
#include "utility/atomic_file.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Scheduling
{
	namespace
	{
		std::chrono::system_clock::time_point SystemNow()
		{
			return std::chrono::system_clock::now();
		}

		std::string NewUuid()
		{
			boost::uuids::random_generator gen;
			return boost::uuids::to_string(gen());
		}

		using TimePoint = std::chrono::system_clock::time_point;

		TimePoint OnceInstant(const Schedule& schedule)
		{
			return FromLocal(static_cast<int>(schedule.date.year()), static_cast<int>(static_cast<unsigned>(schedule.date.month())),
				static_cast<int>(static_cast<unsigned>(schedule.date.day())), schedule.hour, schedule.minute);
		}

		// The next Save() rewrites the whole file, so anything Load() could not use
		// would be lost for good. Keep a copy the user can repair.
		void KeepCopyOfDamagedFile(const std::string& schedules_file)
		{
			if (const auto copy = Utility::PreserveDamagedFile(schedules_file); copy.has_value())
			{
				LogWarning(Channel::Main, [&copy] { return std::format("Scheduler: kept a copy of the damaged schedules file at {}", copy->string()); });
			}
			else
			{
				LogError(Channel::Main, [&schedules_file] { return std::format("Scheduler: could not keep a copy of the damaged schedules file {}", schedules_file); });
			}
		}
	}
	// unnamed namespace

	SchedulerService::SchedulerService(boost::asio::io_context& io_context, Kernel::HubLocator& hub_locator, const Options::Scheduling::SchedulingSettings& settings) :
		m_Settings(settings),
		m_DataHub(hub_locator.Find<Kernel::DataHub>()),
		m_PreferencesHub(hub_locator.TryFind<Kernel::PreferencesHub>()),
		m_Dispatcher(hub_locator.TryFind<Interfaces::ICommandDispatcher>()),
		m_CommandTracker(hub_locator.TryFind<Kernel::CommandTracker>()),
		m_Clock(SystemNow),
		m_Timer(io_context)
	{
		if (m_CommandTracker)
		{
			m_CommandFinishedConnection = m_CommandTracker->CommandFinishedSignal.connect([this](const Kernel::TrackedCommand& command)
			{
				const auto run = std::ranges::find_if(m_AcceptedRuns, [&command](const auto& entry) { return std::ranges::contains(entry.second, command.id); });
				if (run != m_AcceptedRuns.end())
				{
					SettleRun(std::string{ run->first });
				}
			});
		}
	}

	SchedulerService::~SchedulerService()
	{
		// Stop() cancels the asio timer, whose throwing overload can raise
		// boost::system::system_error. A destructor must not let that escape (cpp:S1048).
		// The diagnostic logging can itself throw (std::format / sink write), so it is
		// guarded too — nothing, including the log call, may escape a destructor.
		try
		{
			Stop();
		}
		catch (const std::exception& ex)
		{
			try { LogError(Channel::Main, [&ex] { return std::format("Scheduler: error during shutdown: {}", ex.what()); }); }
			catch (...) { /* the diagnostic log itself must not escape the destructor (cpp:S1048) */ }
		}
		catch (...)
		{
			// Swallow anything else — nothing may escape a destructor.
		}
	}

	void SchedulerService::Start()
	{
		if (m_Running || m_Settings.schedules_file.empty())
		{
			return;
		}

		m_Running = true;
		Load();
		ScheduleTick();

		LogInfo(Channel::Main, [this] { return std::format("Scheduler started ({} schedule(s), file '{}')", m_Schedules.size(), m_Settings.schedules_file); });
	}

	void SchedulerService::Stop()
	{
		if (!m_Running)
		{
			return;
		}
		m_Running = false;
		m_Timer.cancel();
	}

	SchedulerService::LocalMinute SchedulerService::DecomposeLocal(std::chrono::system_clock::time_point tp)
	{
		const std::time_t tt = std::chrono::system_clock::to_time_t(tp);
		std::tm tm{};
		(void)Platform::SafeLocalTime(tm, tt);
		LocalMinute lm;
		// tm_wday is 0=Sunday..6=Saturday; remap to Monday=0..Sunday=6.
		lm.weekday = (tm.tm_wday + 6) % 7;
		lm.hour = tm.tm_hour;
		lm.minute = tm.tm_min;
		lm.key = (static_cast<std::int64_t>(tm.tm_year + 1900) * 100000000)
			+ (static_cast<std::int64_t>(tm.tm_mon + 1) * 1000000)
			+ (static_cast<std::int64_t>(tm.tm_mday) * 10000)
			+ (static_cast<std::int64_t>(tm.tm_hour) * 100)
			+ tm.tm_min;
		return lm;
	}

	void SchedulerService::Tick()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SchedulerService::Tick", std::source_location::current());

		RetryBusy();

		const auto now = m_Clock();
		AssignTargetIds(now);
		const auto minute_key = DecomposeLocal(now).key;

		for (auto& schedule : m_Schedules)
		{
			if (!schedule.enabled)
			{
				continue;
			}

			if (TriggerType::Threshold == schedule.trigger)
			{
				if (TickThreshold(schedule, now)) { Fire(schedule); }
				continue;
			}

			if (TriggerType::Once == schedule.trigger)
			{
				TickOnce(schedule, now);
				continue;
			}

			if (!IsDue(schedule, now))
			{
				continue;
			}

			// Already fired this exact minute -> skip (double-fire guard).
			if (auto it = m_LastFiredMinute.find(schedule.uuid); it != m_LastFiredMinute.end() && it->second == minute_key)
			{
				continue;
			}

			m_LastFiredMinute[schedule.uuid] = minute_key;
			Fire(schedule);
		}
	}

	void SchedulerService::AssignTargetIds(TimePoint now)
	{
		if (!m_FirstTick.has_value())
		{
			m_FirstTick = now;
		}
		if (!m_DataHub || (now - m_FirstTick.value() < EQUIPMENT_SETTLE_TIME))
		{
			return;
		}

		bool is_changed{ false };
		const auto assign = [this, &is_changed](Action& action)
		{
			if (!IsButtonAction(action.type) || action.target_id.has_value() || Kernel::IsSharedAuxillaryName(m_DataHub->Devices, action.target))
			{
				return;
			}
			if (const auto devices = m_DataHub->Devices.FindByLabel(action.target); !devices.empty())
			{
				action.target_id = devices.front()->Id();
				is_changed = true;
			}
		};

		for (auto& schedule : m_Schedules)
		{
			assign(schedule.action);
			std::ranges::for_each(schedule.further_actions, assign);
		}
		if (is_changed)
		{
			Save();
		}
	}

	Schedule SchedulerService::WithPresentLabels(Schedule schedule) const
	{
		const auto refresh = [this](Action& action)
		{
			const auto device = (m_DataHub && action.target_id.has_value()) ? m_DataHub->Devices.FindById(action.target_id.value()) : nullptr;
			if (nullptr != device)
			{
				action.target = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{}).value_or(action.target);
			}
		};
		refresh(schedule.action);
		std::ranges::for_each(schedule.further_actions, refresh);
		return schedule;
	}

	bool SchedulerService::TickThreshold(const Schedule& schedule, TimePoint now)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SchedulerService::TickThreshold", std::source_location::current());

		const auto& [condition, margin, hold_minutes] = schedule.threshold;
		const auto known = m_Thresholds.find(schedule.uuid);

		const auto reading = m_DataHub ? CurrentReading(condition, *m_DataHub) : std::nullopt;
		if (!reading.has_value())
		{
			// Time without a reading does not count towards the hold time.
			if (known != m_Thresholds.end()) { known->second.met_since.reset(); }
			return false;
		}

		if (known == m_Thresholds.end())
		{
			m_Thresholds[schedule.uuid] = ThresholdState{ .armed = IsClearedBy(condition, *reading, margin), .met_since = std::nullopt };
			return false;
		}

		auto& state = known->second;
		if (!state.armed)
		{
			state.armed = IsClearedBy(condition, *reading, margin);
			return false;
		}

		if (!IsMet(condition, *reading))
		{
			state.met_since.reset();
			return false;
		}

		if (!state.met_since.has_value())
		{
			state.met_since = now;
		}
		if (now - *state.met_since < std::chrono::minutes{ hold_minutes })
		{
			return false;
		}

		state = ThresholdState{};
		return true;
	}

	bool SchedulerService::IsDue(const Schedule& schedule, TimePoint now) const
	{
		const auto lm = DecomposeLocal(now);

		if (TriggerType::Sun == schedule.trigger)
		{
			return std::ranges::any_of(SunRunsNear(schedule, now, 0), [&lm](TimePoint run) { return DecomposeLocal(run).key == lm.key; });
		}

		return (schedule.days_of_week & (1u << lm.weekday)) != 0 && schedule.hour == lm.hour && schedule.minute == lm.minute;
	}

	void SchedulerService::TickOnce(Schedule& schedule, TimePoint now)
	{
		const auto due = OnceInstant(schedule);
		if (now < due)
		{
			return;
		}

		// Disable (and save) BEFORE the command is sent: if the app stops in between, the
		// schedule must not run a second time after the restart.
		schedule.enabled = false;
		Save();

		if (now - due > ONCE_GRACE_PERIOD)
		{
			LogWarning(Channel::Main, [&schedule] { return std::format("Scheduler: one-off '{}' was missed", schedule.name); });
			Record(schedule, RunStatus::Missed);
			return;
		}

		Fire(schedule);
	}

	std::vector<std::chrono::system_clock::time_point> SchedulerService::SunRunsNear(const Schedule& schedule, TimePoint around, int days_ahead) const
	{
		std::vector<TimePoint> runs;

		if (!m_PreferencesHub || !m_PreferencesHub->Location.has_value())
		{
			return runs;
		}

		// The solar day can differ from the local calendar date, and the offset can cross
		// midnight, so look one day further on both sides.
		const auto today = std::chrono::floor<std::chrono::days>(around);
		for (int day = -2; day <= days_ahead + 1; ++day)
		{
			const auto event = SunEventTime(today + std::chrono::days{ day }, schedule.sun_event, *m_PreferencesHub->Location);
			if (!event.has_value())
			{
				continue;
			}

			// The selected days are the days of the sunrise or sunset itself.
			if ((schedule.days_of_week & (1u << DecomposeLocal(*event).weekday)) != 0)
			{
				runs.push_back(std::chrono::floor<std::chrono::minutes>(*event + std::chrono::minutes{ schedule.sun_offset_minutes }));
			}
		}

		return runs;
	}

	bool SchedulerService::IsInThePast(const Schedule& schedule) const
	{
		return TriggerType::Once == schedule.trigger && OnceInstant(schedule) + std::chrono::minutes{ 1 } <= m_Clock();
	}

	std::optional<std::chrono::system_clock::time_point> SchedulerService::NextRun(const Schedule& schedule) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SchedulerService::NextRun", std::source_location::current());

		if (!schedule.enabled)
		{
			return std::nullopt;
		}

		const auto now = std::chrono::floor<std::chrono::minutes>(m_Clock());

		switch (schedule.trigger)
		{
		case TriggerType::Once:
			if (const auto due = OnceInstant(schedule); due >= now) { return due; }
			break;

		case TriggerType::Sun:
			for (const auto run : SunRunsNear(schedule, now, 7))
			{
				if (run >= now) { return run; }
			}
			break;

		case TriggerType::Threshold:
			break;   // depends on a reading, so the time cannot be known

		case TriggerType::Weekly:
			{
				const auto today = LocalTime(now);
				for (int day = 0; day <= 7; ++day)
				{
					const auto run = FromLocal(today.tm_year + 1900, today.tm_mon + 1, today.tm_mday + day, schedule.hour, schedule.minute);
					if (run >= now && (schedule.days_of_week & (1u << DecomposeLocal(run).weekday)) != 0) { return run; }
				}
			}
			break;
		}

		return std::nullopt;
	}

	void SchedulerService::RetryBusy()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SchedulerService::RetryBusy", std::source_location::current());

		// Attempt() edits m_BusyRetries, so walk a copy.
		const auto retries = m_BusyRetries;

		for (const auto& [uuid, run] : retries)
		{
			const auto schedule = Get(uuid);
			if (!schedule.has_value())
			{
				m_BusyRetries.erase(uuid);
			}
			else if (auto reason = UnmetCondition(*schedule); 0 == run.next_action && reason.has_value())
			{
				// Not once a scene has started: its own actions can change the readings.
				m_BusyRetries.erase(uuid);
				Record(*schedule, RunStatus::Skipped, std::move(*reason));
			}
			else
			{
				Attempt(*schedule, run);
			}
		}
	}

	void SchedulerService::SupersedeRetries(const Schedule& schedule)
	{
		// The newest instruction for a piece of equipment wins: without this, an ON
		// still waiting for a busy controller could land after the OFF that follows it.
		for (const auto& other : m_Schedules)
		{
			const auto waiting = m_BusyRetries.find(other.uuid);
			if (other.uuid == schedule.uuid || waiting == m_BusyRetries.end())
			{
				continue;
			}

			// Only the actions that are still to be sent matter.
			const auto next_action = waiting->second.next_action;
			bool is_superseded = false;
			for (std::size_t theirs = next_action; theirs < other.ActionCount(); ++theirs)
			{
				for (std::size_t ours = 0; ours < schedule.ActionCount(); ++ours)
				{
					is_superseded = is_superseded || ControlsSameEquipment(other.ActionAt(theirs), schedule.ActionAt(ours));
				}
			}

			if (is_superseded)
			{
				m_BusyRetries.erase(waiting);
				Record(other, RunStatus::Superseded, {}, next_action);
			}
		}
	}

	std::optional<std::string> SchedulerService::UnmetCondition(const Schedule& schedule) const
	{
		for (const auto& condition : schedule.conditions)
		{
			const auto reading = m_DataHub ? CurrentReading(condition, *m_DataHub) : std::nullopt;
			if (!reading.has_value()) { return "reading_unavailable"; }
			if (!IsMet(condition, *reading)) { return "condition_not_met"; }
		}
		return std::nullopt;
	}

	void SchedulerService::Fire(const Schedule& schedule)
	{
		m_AcceptedRuns.erase(schedule.uuid);   // the new run replaces the result of the last one

		// Checked before anything else: a schedule that does not run must not replace an
		// earlier command that is still waiting.
		if (auto reason = UnmetCondition(schedule); reason.has_value())
		{
			LogInfo(Channel::Main, [&schedule, &reason] { return std::format("Scheduler: skipping '{}' ({})", schedule.name, *reason); });
			Record(schedule, RunStatus::Skipped, std::move(*reason));
			return;
		}

		SupersedeRetries(schedule);
		Attempt(schedule, PendingRun{ .deadline = m_Clock() + BUSY_RETRY_WINDOW, .next_action = 0 });
	}

	void SchedulerService::Attempt(const Schedule& schedule, PendingRun run)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SchedulerService::Attempt", std::source_location::current());

		using enum Interfaces::ICommandDispatcher::CommandResult;

		// Someone is working at the panel: automation must not run the equipment.
		if (m_DataHub && m_DataHub->Mode() != Kernel::EquipmentMode::Normal)
		{
			LogWarning(Channel::Main, [this, &schedule] { return std::format("Scheduler: skipping '{}' — controller is in {} mode", schedule.name, magic_enum::enum_name(m_DataHub->Mode())); });
			m_BusyRetries.erase(schedule.uuid);
			Record(schedule, RunStatus::Suppressed, {}, run.next_action);
			return;
		}

		if (!m_Dispatcher)
		{
			LogWarning(Channel::Main, [&schedule] { return std::format("Scheduler: cannot fire '{}' — no command dispatcher available", schedule.name); });
			m_BusyRetries.erase(schedule.uuid);
			Record(schedule, RunStatus::Failed, std::string{ CommandResultToReason(NoSerialAdapter) }, run.next_action);
			return;
		}

		while (run.next_action < schedule.ActionCount())
		{
			const auto& action = schedule.ActionAt(run.next_action);
			const auto result = Dispatch(action);
			LogInfo(Channel::Main, [&schedule, &action, &result] { return std::format("Scheduler fired '{}' ({}) -> {}", schedule.name, ActionTypeToString(action.type), magic_enum::enum_name(result)); });

			if (Success == result)
			{
				// Dispatch is synchronous, so the last tracked command is this one.
				if (m_CommandTracker) { run.command_ids.push_back(m_CommandTracker->LastCommandId()); }

				// Each action of a scene gets the full retry window.
				++run.next_action;
				run.deadline = m_Clock() + BUSY_RETRY_WINDOW;
				continue;
			}

			if (Busy == result && m_Clock() < run.deadline)
			{
				m_BusyRetries[schedule.uuid] = run;
				Record(schedule, RunStatus::Retrying, {}, run.next_action);
				return;
			}

			m_BusyRetries.erase(schedule.uuid);

			if (Busy == result)
			{
				LogWarning(Channel::Main, [&schedule] { return std::format("Scheduler: gave up on '{}' — the controller stayed busy", schedule.name); });
				Record(schedule, RunStatus::Busy, {}, run.next_action);
			}
			else
			{
				Record(schedule, RunStatus::Failed, std::string{ CommandResultToReason(result) }, run.next_action);
			}
			return;
		}

		m_BusyRetries.erase(schedule.uuid);
		Record(schedule, RunStatus::Accepted);

		if (!run.command_ids.empty())
		{
			m_AcceptedRuns[schedule.uuid] = std::move(run.command_ids);
			SettleRun(schedule.uuid);   // every command can have finished already
		}
	}

	void SchedulerService::SettleRun(const std::string& uuid)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SchedulerService::SettleRun", std::source_location::current());

		const auto run = m_AcceptedRuns.find(uuid);
		const auto schedule = Get(uuid);
		if (run == m_AcceptedRuns.end() || !schedule.has_value())
		{
			return;
		}

		// The result of a scene is that of its worst action, and of the first one if several are equal.
		auto status = RunStatus::Applied;
		std::size_t action_index = 0;

		for (std::size_t index = 0; index < run->second.size(); ++index)
		{
			// A command that the tracker has forgotten finished long ago with a result nobody saw.
			const auto command = m_CommandTracker->Find(run->second[index]);
			const auto state = command.has_value() ? command->state : Kernel::CommandState::Unconfirmed;

			if (Kernel::CommandState::Queued == state)
			{
				return;
			}

			if (Kernel::CommandState::Failed == state && RunStatus::Failed != status)
			{
				status = RunStatus::Failed;
				action_index = index;
			}
			else if (Kernel::CommandState::Unconfirmed == state && RunStatus::Applied == status)
			{
				status = RunStatus::Unconfirmed;
				action_index = index;
			}
		}

		m_AcceptedRuns.erase(run);
		Record(*schedule, status, RunStatus::Failed == status ? "not_sent" : "", action_index);
	}

	Interfaces::ICommandDispatcher::CommandResult SchedulerService::Dispatch(const Action& action) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SchedulerService::Dispatch", std::source_location::current());

		using DA = Interfaces::ICommandDispatcher::DeviceAction;

		const auto command_device = [this, &action](DA device_action)
		{
			return action.target_id.has_value() ? m_Dispatcher->CommandByUuid(action.target_id.value(), device_action) : m_Dispatcher->CommandByLabel(action.target, device_action);
		};

		switch (action.type)
		{
		case ActionType::ButtonOn:
			return command_device(DA::On);
		case ActionType::ButtonOff:
			return command_device(DA::Off);
		case ActionType::ButtonToggle:
			return command_device(DA::Toggle);
		case ActionType::PoolSetpoint:
			return m_Dispatcher->SetPoolSetpoint(static_cast<std::uint8_t>(action.value));
		case ActionType::SpaSetpoint:
			return m_Dispatcher->SetSpaSetpoint(static_cast<std::uint8_t>(action.value));
		case ActionType::ChlorinatorPercent:
			// Without a body in its name this action has always meant the pool.
			return m_Dispatcher->SetChlorinatorPercentage(static_cast<std::uint8_t>(action.value), Kernel::BodyOfWaterIds::Pool);
		case ActionType::SpaChlorinatorPercent:
			return m_Dispatcher->SetChlorinatorPercentage(static_cast<std::uint8_t>(action.value), Kernel::BodyOfWaterIds::Spa);
		case ActionType::ChlorinatorBoostOn:
			return m_Dispatcher->SetChlorinatorBoost(true);
		case ActionType::ChlorinatorBoostOff:
			return m_Dispatcher->SetChlorinatorBoost(false);
		case ActionType::HeaterOn:
		case ActionType::HeaterOff:
			if (const auto heater = HeaterFromTarget(action.target); heater.has_value())
			{
				return m_Dispatcher->SetHeaterMode(*heater, ActionType::HeaterOn == action.type);
			}
			break;
		case ActionType::CirculationMode:
			if (auto mode = magic_enum::enum_cast<Kernel::CirculationModes>(action.target); mode.has_value())
			{
				return m_Dispatcher->SetCirculationMode(mode.value());
			}
			break;
		}

		return Interfaces::ICommandDispatcher::CommandResult::InvalidValue;
	}

	void SchedulerService::Record(const Schedule& schedule, RunStatus status, std::string reason, std::size_t action_index)
	{
		// A retry that is still waiting keeps its first timestamp and is not written to
		// disk: only a settled outcome is worth a file write.
		const std::size_t action = schedule.IsScene() && RunStatus::Accepted != status && RunStatus::Applied != status && RunStatus::Skipped != status ? action_index + 1 : 0;

		if (auto it = m_LastResults.find(schedule.uuid); RunStatus::Retrying == status && it != m_LastResults.end() && RunStatus::Retrying == it->second.status)
		{
			it->second.action = action;
			return;
		}

		m_LastResults[schedule.uuid] = RunResult{ .status = status, .at = std::chrono::system_clock::to_time_t(m_Clock()), .reason = std::move(reason), .action = action };

		if (RunStatus::Retrying != status)
		{
			Save();
		}
	}

	std::optional<RunResult> SchedulerService::LastResult(std::string_view uuid) const
	{
		if (auto it = m_LastResults.find(uuid); it != m_LastResults.end()) { return it->second; }
		return std::nullopt;
	}

	nlohmann::json SchedulerService::Describe(const Schedule& schedule) const
	{
		auto json = DescribeForFile(schedule);
		json["next_run_local"] = nullptr;
		if (const auto next = NextRun(schedule); next.has_value())
		{
			const auto tm = LocalTime(*next);
			json["next_run_local"] = std::format("{:04d}-{:02d}-{:02d}T{:02d}:{:02d}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
		}
		return json;
	}

	nlohmann::json SchedulerService::DescribeForFile(const Schedule& schedule) const
	{
		auto json = ToJson(schedule);
		if (const auto result = LastResult(schedule.uuid); result.has_value())
		{
			json["last_result"] = ToJson(*result);
		}
		return json;
	}

	void SchedulerService::Load()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SchedulerService::Load", std::source_location::current());

		m_Schedules.clear();
		m_FiltrationRuns.clear();
		m_UnreadableEntries.clear();
		m_LastResults.clear();

		if (!std::filesystem::exists(m_Settings.schedules_file))
		{
			return;
		}

		try
		{
			std::ifstream in(m_Settings.schedules_file, std::ios::binary);
			nlohmann::json json = nlohmann::json::parse(in, nullptr, /*allow_exceptions=*/true, /*ignore_comments=*/true);
			if (!json.is_array())
			{
				LogWarning(Channel::Main, "Scheduler: schedules file is not a JSON array; ignoring");
				KeepCopyOfDamagedFile(m_Settings.schedules_file);
				return;
			}


			for (const auto& entry : json)
			{
				std::string error;
				if (IsFiltrationRunEntry(entry))
				{
					if (auto program = FiltrationRunFromJson(entry, error); program.has_value()) { m_FiltrationRuns.push_back(std::move(*program)); }
					else { m_UnreadableEntries.push_back(entry); }
				}
				else if (auto schedule = FromJson(entry, error); schedule.has_value())
				{
					if (schedule->uuid.empty()) { schedule->uuid = NewUuid(); }
					if (entry.contains("last_result"))
					{
						if (auto result = RunResultFromJson(entry["last_result"]); result.has_value() && RunStatus::Retrying != result->status) { m_LastResults[schedule->uuid] = std::move(*result); }
					}
					m_Schedules.push_back(std::move(*schedule));
				}
				else
				{
					// Tolerate one bad entry rather than rejecting the whole file, and keep it:
					// it may have been written by a newer version.
					LogWarning(Channel::Main, [&error] { return std::format("Scheduler: skipping invalid schedule entry (kept in the file): {}", error); });
					m_UnreadableEntries.push_back(entry);
				}
			}

		}
		catch (const nlohmann::json::exception& ex)
		{
			// Narrowed from a generic catch (cpp:S1181): parsing the schedules file and
			// converting its entries can only fail with an nlohmann json exception
			// (parse_error on malformed input, type_error on a bad field).
			LogError(Channel::Main, [&ex] { return std::format("Scheduler: failed to load schedules file: {}", ex.what()); });
			KeepCopyOfDamagedFile(m_Settings.schedules_file);
		}
	}

	bool SchedulerService::Save() const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SchedulerService::Save", std::source_location::current());

		if (m_Settings.schedules_file.empty())
		{
			return false;
		}

		try
		{
			nlohmann::json array = nlohmann::json::array();
			for (const auto& schedule : m_Schedules)
			{
				array.push_back(DescribeForFile(schedule));
			}
			// An older version of the app cannot read these entries, but keeps them.
			for (const auto& program : m_FiltrationRuns)
			{
				array.push_back(FiltrationRunToJson(program));
			}
			for (const auto& entry : m_UnreadableEntries)
			{
				array.push_back(entry);
			}

			if (const auto written = Utility::WriteFileAtomically(m_Settings.schedules_file, array.dump(2)); !written.has_value())
			{
				LogError(Channel::Main, [&written] { return std::format("Scheduler: failed to save schedules file: {}", written.error()); });
			}
			else
			{
				return true;
			}
		}
		catch (const nlohmann::json::exception& ex)
		{
			// Serialising the schedules (array.dump) can raise a json type_error.
			LogError(Channel::Main, [&ex] { return std::format("Scheduler: failed to save schedules file: {}", ex.what()); });
		}
		return false;
	}

	bool SchedulerService::IsFiltrationRun(const ControllerSchedule& program) const
	{
		return std::ranges::any_of(m_FiltrationRuns, [&program](const ControllerSchedule& marked) { return IsSameProgram(marked, program); });
	}

	bool SchedulerService::SetFiltrationRun(const ControllerSchedule& program, bool is_filtration_run)
	{
		if (IsFiltrationRun(program) == is_filtration_run)
		{
			return true;
		}

		const auto before = m_FiltrationRuns;
		if (is_filtration_run) { m_FiltrationRuns.push_back(program); }
		else { std::erase_if(m_FiltrationRuns, [&program](const ControllerSchedule& marked) { return IsSameProgram(marked, program); }); }

		if (Save())
		{
			return true;
		}
		m_FiltrationRuns = before;
		return false;
	}

	std::vector<Schedule> SchedulerService::List() const
	{
		std::vector<Schedule> schedules;
		schedules.reserve(m_Schedules.size());
		std::ranges::transform(m_Schedules, std::back_inserter(schedules), [this](const Schedule& schedule) { return WithPresentLabels(schedule); });
		return schedules;
	}

	std::optional<Schedule> SchedulerService::Get(std::string_view uuid) const
	{
		for (const auto& schedule : m_Schedules)
		{
			if (schedule.uuid == uuid) { return WithPresentLabels(schedule); }
		}
		return std::nullopt;
	}

	Schedule SchedulerService::Create(Schedule schedule)
	{
		schedule.uuid = NewUuid();
		m_Schedules.push_back(schedule);
		Save();
		return schedule;
	}

	bool SchedulerService::CreatePair(Schedule& first, Schedule& second)
	{
		first.uuid = NewUuid();
		second.uuid = NewUuid();
		m_Schedules.push_back(first);
		m_Schedules.push_back(second);
		if (Save())
		{
			return true;
		}
		m_Schedules.resize(m_Schedules.size() - 2);
		return false;
	}

	bool SchedulerService::Replace(std::string_view uuid, Schedule schedule)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SchedulerService::Replace", std::source_location::current());

		for (auto& existing : m_Schedules)
		{
			if (existing.uuid == uuid)
			{
				schedule.uuid = uuid;
				m_BusyRetries.erase(schedule.uuid);
				m_AcceptedRuns.erase(schedule.uuid);
				m_Thresholds.erase(schedule.uuid);
				if (const auto it = m_LastResults.find(uuid); it != m_LastResults.end() && RunStatus::Retrying == it->second.status)
				{
					m_LastResults.erase(it);
				}
				existing = std::move(schedule);
				Save();
				return true;
			}
		}
		return false;
	}

	bool SchedulerService::Remove(const std::string& uuid)
	{
		for (auto it = m_Schedules.begin(); it != m_Schedules.end(); ++it)
		{
			if (it->uuid == uuid)
			{
				m_Schedules.erase(it);
				m_LastFiredMinute.erase(uuid);
				m_BusyRetries.erase(uuid);
				m_AcceptedRuns.erase(uuid);
				m_Thresholds.erase(uuid);
				m_LastResults.erase(uuid);
				Save();
				return true;
			}
		}
		return false;
	}

	void SchedulerService::ScheduleTick()
	{
		if (!m_Running)
		{
			return;
		}

		// Tick every 30s so the matching minute is never missed by more than that;
		// the per-minute double-fire guard makes the sub-minute cadence safe. Tick
		// faster while a command is waiting for a busy controller.
		m_Timer.expires_after(m_BusyRetries.empty() ? TICK_INTERVAL : BUSY_RETRY_INTERVAL);
		m_Timer.async_wait([this](const boost::system::error_code& ec)
		{
			if (ec || !m_Running) { return; }
			Tick();
			ScheduleTick();
		});
	}

}
// namespace AqualinkAutomate::Scheduling
