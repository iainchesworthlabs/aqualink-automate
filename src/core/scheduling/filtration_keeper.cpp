#include <algorithm>
#include <format>
#include <source_location>
#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/heater_status.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/body_of_water_ids.h"
#include "kernel/data_hub.h"
#include "kernel/hub_locator.h"
#include "kernel/panel_activity.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "scheduling/filtration_keeper.h"
#include "scheduling/local_time.h"
#include "scheduling/scheduler_service.h"
#include "utility/case_insensitive_comparision.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Scheduling
{
	namespace
	{
		using Kernel::AuxillaryTraitsTypes::LabelTrait;
		using Kernel::AuxillaryTraitsTypes::ReportedOnState;

		std::string LabelOf(const Kernel::AuxillaryDevice& device)
		{
			return device.AuxillaryTraits.TryGet(LabelTrait{}).value_or(std::string{});
		}

		bool IsSpaHeater(const Kernel::AuxillaryDevice& heater)
		{
			return Kernel::BodyOfWaterIds::Spa == heater.AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::BodyOfWaterTrait{});
		}

		bool IsHeating(const Kernel::AuxillaryDevice& heater)
		{
			return Kernel::HeaterStatuses::Heating == heater.AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::HeaterStatusTrait{});
		}

		// The end of the period of `program` that contains `now`. A period can continue after midnight.
		std::optional<FiltrationKeeper::SystemTime> EndOfPeriodAt(const ControllerSchedule& program, FiltrationKeeper::SystemTime now)
		{
			const auto today = LocalTime(now);
			const auto instant = [&today](int days, int hour, int minute) { return FromLocal(today.tm_year + 1900, today.tm_mon + 1, today.tm_mday + days, hour, minute); };
			const bool is_overnight = std::pair{ program.off_hour, program.off_minute } <= std::pair{ program.on_hour, program.on_minute };

			for (const int day : { 0, -1 })
			{
				const auto start = instant(day, program.on_hour, program.on_minute);
				const auto end = instant(is_overnight ? day + 1 : day, program.off_hour, program.off_minute);
				const bool is_selected_day = 0 != (program.days_of_week & (1u << SchedulerService::DecomposeLocal(start).weekday));
				if (is_selected_day && (start <= now) && (now < end))
				{
					return end;
				}
			}
			return std::nullopt;
		}

		bool IsNear(int hour, int minute, const std::tm& time)
		{
			constexpr std::chrono::minutes ONE_DAY{ std::chrono::days{ 1 } };
			const auto difference = std::chrono::abs(std::chrono::minutes{ ((time.tm_hour - hour) * 60) + (time.tm_min - minute) });
			return std::min(difference, ONE_DAY - difference) <= FiltrationKeeper::PROGRAM_TIME_TOLERANCE;
		}
	}
	// unnamed namespace

	std::string_view FiltrationStatusToString(FiltrationKeeper::Status status)
	{
		using enum FiltrationKeeper::Status;

		switch (status)
		{
		case Idle:        return "idle";
		case Running:     return "running";
		case Restarting:  return "restarting";
		case SwitchedOff: return "switched_off";
		case GaveUp:      return "gave_up";
		}
		return "idle";
	}

	FiltrationKeeper::FiltrationKeeper(Kernel::HubLocator& hub_locator, std::shared_ptr<ControllerScheduleStore> store, std::shared_ptr<SchedulerService> service) :
		m_DataHub(hub_locator.Find<Kernel::DataHub>()),
		m_Dispatcher(hub_locator.TryFind<Interfaces::ICommandDispatcher>()),
		m_Store(std::move(store)),
		m_Service(std::move(service))
	{
	}

	FiltrationKeeper::Status FiltrationKeeper::CurrentStatus() const
	{
		return m_Run.has_value() ? m_Run->status : Status::Idle;
	}

	std::vector<std::string> FiltrationKeeper::PumpNames() const
	{
		std::vector<std::string> names;
		// On a panel with separate equipment, the causes of a stop by the panel are not known.
		if (!m_DataHub->HasSeparateEquipment())
		{
			for (const auto& pump : m_DataHub->FilterPumps())
			{
				if (auto name = LabelOf(*pump); !name.empty()) { names.push_back(std::move(name)); }
			}
		}
		return names;
	}

	std::shared_ptr<Kernel::AuxillaryDevice> FiltrationKeeper::PumpOf(const ControllerSchedule& program) const
	{
		if (!m_DataHub->HasSeparateEquipment())
		{
			for (const auto& pump : m_DataHub->FilterPumps())
			{
				if (Utility::EqualsCaseInsensitive(LabelOf(*pump), program.target)) { return pump; }
			}
		}
		return nullptr;
	}

	std::optional<FiltrationKeeper::Run> FiltrationKeeper::FindRun(SystemTime now) const
	{
		if (ControllerScheduleStatus::Available != m_Store->Status())
		{
			return std::nullopt;
		}

		// The list has only the programs of the active group, so a program of the other group does nothing.
		for (const auto& program : m_Store->List())
		{
			if (!program.enabled || !m_Service->IsFiltrationRun(program) || (nullptr == PumpOf(program)))
			{
				continue;
			}
			if (const auto end = EndOfPeriodAt(program, now); end.has_value())
			{
				return Run{ .program = program, .end = end.value() };
			}
		}
		return std::nullopt;
	}

	void FiltrationKeeper::Update(SystemTime now, SteadyTime steady_now)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("FiltrationKeeper::Update", std::source_location::current());

		FollowHeaters(now, steady_now);

		auto run = FindRun(now);
		if (!run.has_value() || !m_Run.has_value() || !IsSameProgram(run->program, m_Run->program) || (run->end != m_Run->end))
		{
			if (m_Run.has_value() && m_Run->restarted_at.has_value())
			{
				// The program of the controller switches the pump off. Do it here only if it does not.
				m_ToFinish = std::move(m_Run);
				m_FinishAfter = m_ToFinish->end + END_MARGIN;
			}
			m_Run = std::move(run);

			// A new read of the programs can remove a program from the list for a short time.
			if (m_Run.has_value() && m_ToFinish.has_value() && IsSameProgram(m_Run->program, m_ToFinish->program) && (m_Run->end == m_ToFinish->end))
			{
				m_Run = std::exchange(m_ToFinish, std::nullopt);
			}
		}
		else
		{
			m_Run->program = run->program;   // a new read can change the id
		}

		const auto pump = m_Run.has_value() ? PumpOf(m_Run->program) : (m_ToFinish.has_value() ? PumpOf(m_ToFinish->program) : nullptr);
		if ((nullptr == pump) || (Kernel::EquipmentMode::Normal != m_DataHub->Mode()))
		{
			// Service and Timeout mode switch equipment off, and somebody can be at work there. The app
			// does nothing, and does not count the stop.
			m_IsPumpOn.reset();
			m_ToFinish.reset();
			if (m_Run.has_value() && (Status::Restarting == m_Run->status))
			{
				m_Run->status = Status::SwitchedOff;
			}
			return;
		}

		const auto was_on = std::exchange(m_IsPumpOn, ReportedOnState(*pump));
		if (true == m_IsPumpOn)
		{
			if (true != was_on) { m_PumpOnSince = steady_now; }
			if (m_Run.has_value())
			{
				if (Status::Restarting == m_Run->status) { ++m_Run->restarts; }
				m_Run->status = Status::Running;
				m_Run->next_command_at.reset();
			}
		}
		else if ((false == m_IsPumpOn) && m_Run.has_value())
		{
			if (true == was_on) { OnPumpStopped(now, steady_now); }
			if ((Status::Restarting == m_Run->status) && (steady_now >= m_Run->next_command_at.value_or(steady_now))) { Restart(steady_now); }
		}

		FinishRun(now, steady_now);
	}

	void FiltrationKeeper::FollowHeaters(SystemTime now, SteadyTime steady_now)
	{
		using enum Kernel::PanelActivities;
		if (const auto activity = m_DataHub->PanelActivity(steady_now); (HeaterCooldown == activity) || (TemperatureCheck == activity))
		{
			m_PanelActivityAt = steady_now;
		}

		const auto time = LocalTime(now);
		for (const auto& heater : m_DataHub->Heaters())
		{
			const auto is_enabled = ReportedOnState(*heater);
			if (IsSpaHeater(*heater) || !is_enabled.has_value())
			{
				continue;
			}

			const auto [known, is_new] = m_EnabledHeaters.try_emplace(heater->Id(), is_enabled.value());
			if (is_new || (known->second == is_enabled.value()))
			{
				continue;
			}
			known->second = is_enabled.value();

			// A person can also switch a heater. Only a change at the time of its program is by the panel.
			const auto label = LabelOf(*heater);
			const bool is_program_time = std::ranges::any_of(m_Store->List(), [&](const ControllerSchedule& program)
			{
				return Utility::EqualsCaseInsensitive(program.target, label)
					&& (is_enabled.value() ? IsNear(program.on_hour, program.on_minute, time) : IsNear(program.off_hour, program.off_minute, time));
			});
			if (is_program_time) { m_HeaterProgramAt = steady_now; }
		}
	}

	bool FiltrationKeeper::IsStopByPanel(SteadyTime steady_now) const
	{
		const auto is_recent = [steady_now](const std::optional<SteadyTime>& event, std::chrono::seconds limit) { return event.has_value() && ((steady_now - event.value()) <= limit); };

		// Somebody switched the pump off, and did not switch it on again with the app after that. If somebody
		// did so at the panel, the app does not know it, but the pump is then on for longer than a cooldown.
		// An empty optional is less than each time.
		const auto commanded_off = m_DataHub->FilterPumpCommandedOffAt();
		if (is_recent(commanded_off, Kernel::DataHub::HEATER_COOLDOWN_LIMIT) && (commanded_off >= m_PumpOnSince) && (commanded_off >= m_DataHub->FilterPumpCommandedOnAt()))
		{
			return false;
		}

		// "All Off" also switches the heaters off. The panel stops the pump for a reason of its own only
		// while a heater is enabled, or when the program of a heater has just ended.
		const bool is_heater_enabled = std::ranges::any_of(m_EnabledHeaters, [](const auto& heater) { return heater.second; });
		if (!is_heater_enabled && !is_recent(m_HeaterProgramAt, HEATER_PROGRAM_LIMIT))
		{
			return false;
		}
		return is_recent(m_PanelActivityAt, ACTIVITY_LIMIT) || is_recent(m_HeaterProgramAt, HEATER_CHANGE_LIMIT);
	}

	void FiltrationKeeper::OnPumpStopped(SystemTime now, SteadyTime steady_now)
	{
		if ((m_Run->end - now) <= END_MARGIN)
		{
			return;   // possibly the end of the program
		}

		if (!IsStopByPanel(steady_now))
		{
			LogInfo(Channel::Main, "Filtration run: somebody switched the filter pump off, so it stays off until the next run");
			m_Run->status = Status::SwitchedOff;
			return;
		}

		LogInfo(Channel::Main, "Filtration run: the panel stopped the filter pump before the end of its program");
		m_Run->status = Status::Restarting;
		m_Run->next_command_at = steady_now + RESTART_DELAY;
	}

	void FiltrationKeeper::Restart(SteadyTime steady_now)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("FiltrationKeeper::Restart", std::source_location::current());

		const auto pump = PumpOf(m_Run->program);
		if (m_Run->commands >= MAX_COMMANDS_PER_RUN)
		{
			LogWarning(Channel::Main, "Filtration run: the filter pump does not stay on, so the app does not switch it on again in this run");
			m_Run->status = Status::GaveUp;
			return;
		}

		const auto result = SwitchPump(*pump, true);
		if (Interfaces::ICommandDispatcher::CommandResult::Busy == result)
		{
			m_Run->next_command_at = steady_now + BUSY_RETRY_INTERVAL;
			return;
		}

		LogInfo(Channel::Main, [result] { return std::format("Filtration run: the app switches the filter pump on again -> {}", magic_enum::enum_name(result)); });
		++m_Run->commands;
		m_Run->restarted_at = steady_now;
		m_Run->next_command_at = steady_now + NO_EFFECT_TIMEOUT;
	}

	void FiltrationKeeper::FinishRun(SystemTime now, SteadyTime steady_now)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("FiltrationKeeper::FinishRun", std::source_location::current());

		if (!m_ToFinish.has_value())
		{
			return;
		}

		// Another run needs the pump, the pump stopped, or somebody started it after the app did.
		const auto commanded_on = m_DataHub->FilterPumpCommandedOnAt();
		const bool is_started_by_other = commanded_on.has_value() && (commanded_on.value() > (m_ToFinish->restarted_at.value() + BUSY_RETRY_INTERVAL));
		if (m_Run.has_value() || (false == m_IsPumpOn) || is_started_by_other || m_DataHub->SpaMode())
		{
			m_ToFinish.reset();
			return;
		}

		// If the panel heats, it needs the pump, and it keeps the pump on after that to cool the heater.
		const bool is_heating = std::ranges::any_of(m_DataHub->Heaters(), [](const auto& heater) { return IsHeating(*heater); });
		if ((now < m_FinishAfter) || is_heating || (Kernel::PanelActivities::NoActivity != m_DataHub->PanelActivity(steady_now)))
		{
			return;
		}

		const bool is_other_program_active = std::ranges::any_of(m_Store->List(), [&](const ControllerSchedule& program)
		{
			return program.enabled && Utility::EqualsCaseInsensitive(program.target, m_ToFinish->program.target) && EndOfPeriodAt(program, now).has_value();
		});
		if (is_other_program_active)
		{
			m_ToFinish.reset();
			return;
		}

		const auto pump = PumpOf(m_ToFinish->program);
		const auto result = SwitchPump(*pump, false);
		if (Interfaces::ICommandDispatcher::CommandResult::Busy == result)
		{
			m_FinishAfter = now + BUSY_RETRY_INTERVAL;
			return;
		}
		LogInfo(Channel::Main, [result] { return std::format("Filtration run: the run ended, so the app switches the filter pump off -> {}", magic_enum::enum_name(result)); });
		m_ToFinish.reset();
	}

	Interfaces::ICommandDispatcher::CommandResult FiltrationKeeper::SwitchPump(const Kernel::AuxillaryDevice& pump, bool is_on) const
	{
		using Dispatcher = Interfaces::ICommandDispatcher;
		return m_Dispatcher
			? m_Dispatcher->CommandByUuid(pump.Id(), is_on ? Dispatcher::DeviceAction::On : Dispatcher::DeviceAction::Off)
			: Dispatcher::CommandResult::NoSerialAdapter;
	}

}
// namespace AqualinkAutomate::Scheduling
