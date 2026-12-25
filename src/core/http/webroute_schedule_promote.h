#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::Scheduling { class ControllerScheduleStore; class ScheduleHandover; class SchedulerService; }
namespace AqualinkAutomate::Interfaces { class ICommandDispatcher; }

namespace AqualinkAutomate::Kernel { class CommandTracker; }

namespace AqualinkAutomate::HTTP
{
	inline constexpr char SCHEDULE_PROMOTE_ROUTE_URL[] = "/api/schedules/{uuid}/promote";

	// POST /api/schedules/{uuid}/promote -- promote an app schedule to the controller. The named app
	// schedule (a button_on or button_off point) is paired with its complement (the matching
	// button_off/on on the same target + days) to form an on->off SPAN, which is checked against the
	// controller's constraints and, if representable, created on the controller (async, via the
	// ControllerScheduleWriter). When several complements fit, the one that makes the shortest span is
	// used. The two app schedules stay active until the controller lists the program and are then
	// removed (see ScheduleHandover). 404 unknown uuid, 422 disabled or no complement to form a span,
	// 400 not representable (with blocker codes), 409 panel busy, promotion already under way or
	// program already on the controller (`reason`), 503 no scheduler/dispatcher. Requires schedules.edit.
	class WebRoute_SchedulePromote : public Interfaces::IWebRoute<SCHEDULE_PROMOTE_ROUTE_URL>
	{
	public:
		explicit WebRoute_SchedulePromote(std::shared_ptr<Scheduling::SchedulerService> service,
			std::shared_ptr<Interfaces::ICommandDispatcher> dispatcher = {},
			std::shared_ptr<Scheduling::ControllerScheduleStore> store = {},
			std::shared_ptr<Scheduling::ScheduleHandover> handover = {},
			std::shared_ptr<Kernel::CommandTracker> command_tracker = {});
		~WebRoute_SchedulePromote() override = default;

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SCHEDULES_EDIT };
		}

	private:
		std::shared_ptr<Scheduling::SchedulerService> m_Service;
		std::shared_ptr<Interfaces::ICommandDispatcher> m_Dispatcher;
		std::shared_ptr<Scheduling::ControllerScheduleStore> m_Store;
		std::shared_ptr<Scheduling::ScheduleHandover> m_Handover;
		std::shared_ptr<Kernel::CommandTracker> m_CommandTracker;
	};

}
// namespace AqualinkAutomate::HTTP
