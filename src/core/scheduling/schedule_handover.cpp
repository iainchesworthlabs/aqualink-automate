#include <algorithm>
#include <format>
#include <source_location>
#include <utility>

#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "scheduling/promotion_constraints.h"
#include "scheduling/schedule_handover.h"
#include "scheduling/scheduler_service.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Scheduling
{

	ScheduleHandover::ScheduleHandover(std::shared_ptr<ControllerScheduleStore> store, std::shared_ptr<SchedulerService> service) :
		m_Store(std::move(store)),
		m_Service(std::move(service)),
		m_Clock([] { return std::chrono::steady_clock::now(); })
	{
	}

	void ScheduleHandover::Await(std::string on_uuid, std::string off_uuid, ControllerSchedule program)
	{
		m_Pending.push_back(Pending{ std::move(on_uuid), std::move(off_uuid), std::move(program), m_Clock() + CONFIRM_TIMEOUT });
	}

	bool ScheduleHandover::IsAwaiting(const std::string& uuid)
	{
		DropExpired();
		return std::ranges::any_of(m_Pending, [&uuid](const Pending& pending) { return (pending.on_uuid == uuid) || (pending.off_uuid == uuid); });
	}

	void ScheduleHandover::Settle()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ScheduleHandover::Settle", std::source_location::current());

		if (!m_Store || !m_Service)
		{
			return;
		}

		DropExpired();

		std::erase_if(m_Pending, [this](const Pending& pending)
		{
			if (!std::ranges::any_of(m_Store->List(), [&pending](const ControllerSchedule& entry) { return IsSameProgram(entry, pending.program); }))
			{
				return false;
			}

			if (!StillDescribes(pending))
			{
				LogInfo(Channel::Main, [&pending] { return std::format("Promotion of '{}': the app schedules changed while the controller was being updated; keeping them", pending.program.target); });
				return true;
			}

			m_Service->Remove(pending.on_uuid);
			m_Service->Remove(pending.off_uuid);
			LogInfo(Channel::Main, [&pending] { return std::format("Promotion of '{}' confirmed by the controller; app schedules removed", pending.program.target); });
			return true;
		});
	}

	void ScheduleHandover::DropExpired()
	{
		const auto now = m_Clock();
		std::erase_if(m_Pending, [now](const Pending& pending)
		{
			if (now < pending.deadline)
			{
				return false;
			}
			LogWarning(Channel::Main, [&pending] { return std::format("Promotion of '{}' was not confirmed by the controller; the app schedules stay active", pending.program.target); });
			return true;
		});
	}

	bool ScheduleHandover::StillDescribes(const Pending& pending) const
	{
		const auto on_schedule = m_Service->Get(pending.on_uuid);
		const auto off_schedule = m_Service->Get(pending.off_uuid);
		if (!on_schedule.has_value() || !off_schedule.has_value() || !on_schedule->enabled || !off_schedule->enabled)
		{
			return false;
		}

		std::string error;
		const auto current = BuildPromotionCandidate(*on_schedule, *off_schedule, error);
		return current.has_value() && IsSameProgram(*current, pending.program);
	}

}
// namespace AqualinkAutomate::Scheduling
