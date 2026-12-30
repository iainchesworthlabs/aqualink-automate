#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::Scheduling
{
	class ControllerScheduleStore;
	class FiltrationKeeper;
	class SchedulerService;
}

namespace AqualinkAutomate::Interfaces
{
	class ICommandDispatcher;
}

namespace AqualinkAutomate::Kernel { class CommandTracker; }

namespace AqualinkAutomate::HTTP
{
	inline constexpr char CONTROLLER_SCHEDULES_ROUTE_URL[] = "/api/controller/schedules";
	inline constexpr char CONTROLLER_SCHEDULE_ITEM_ROUTE_URL[] = "/api/controller/schedules/{id}";
	inline constexpr char CONTROLLER_SCHEDULES_REFRESH_ROUTE_URL[] = "/api/controller/schedules/refresh";

	// Collection route for the controller's internal schedules (its built-in timers/programs).
	// GET returns { "status", "active_group", "schedules": [...] } from the read store. POST creates
	// a program on the controller by driving a capable panel's Program menu (async): the body is a
	// controller-schedule ({ target, days_of_week, on_local, off_local, name?, group? }); on success
	// (a write queued) it answers 200 and the caller polls GET for the result. 400 on a bad body,
	// 503 when no writer/dispatcher is present, 405 for other verbs.
	class WebRoute_ControllerSchedules : public Interfaces::IWebRoute<CONTROLLER_SCHEDULES_ROUTE_URL>
	{
	public:
		explicit WebRoute_ControllerSchedules(std::shared_ptr<Scheduling::ControllerScheduleStore> store,
			std::shared_ptr<Interfaces::ICommandDispatcher> dispatcher = {},
			std::shared_ptr<Kernel::CommandTracker> command_tracker = {},
			std::shared_ptr<Scheduling::SchedulerService> service = {},
			std::shared_ptr<const Scheduling::FiltrationKeeper> keeper = {});
		~WebRoute_ControllerSchedules() override = default;

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb method) const override
		{
			if ((boost::beast::http::verb::get == method) || (boost::beast::http::verb::head == method))
			{
				return { .Action = Auth::Vocabulary::SCHEDULES_VIEW };
			}
			return { .Action = Auth::Vocabulary::SCHEDULES_EDIT };
		}

	private:
		std::shared_ptr<Scheduling::ControllerScheduleStore> m_Store;
		std::shared_ptr<Interfaces::ICommandDispatcher> m_Dispatcher;
		std::shared_ptr<Kernel::CommandTracker> m_CommandTracker;
		std::shared_ptr<Scheduling::SchedulerService> m_Service;
		std::shared_ptr<const Scheduling::FiltrationKeeper> m_Keeper;
	};

	// Item route: DELETE /api/controller/schedules/{id} removes the program whose id matches a
	// currently-listed controller schedule (resolved from the read store, then dispatched to a
	// ControllerScheduleWriter). PUT /api/controller/schedules/{id} edits that program in place: the
	// body is a controller-schedule ({ target, days_of_week, on_local, off_local, name?, group? });
	// on success (a write queued) it answers 200 and the caller polls GET for the result. 404 unknown
	// id, 400 on a bad/not-representable body, 503 no dispatcher, 405 for other verbs.
	class WebRoute_ControllerSchedule : public Interfaces::IWebRoute<CONTROLLER_SCHEDULE_ITEM_ROUTE_URL>
	{
	public:
		explicit WebRoute_ControllerSchedule(std::shared_ptr<Scheduling::ControllerScheduleStore> store,
			std::shared_ptr<Interfaces::ICommandDispatcher> dispatcher = {},
			std::shared_ptr<Kernel::CommandTracker> command_tracker = {},
			std::shared_ptr<Scheduling::SchedulerService> service = {});
		~WebRoute_ControllerSchedule() override = default;

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb method) const override
		{
			if ((boost::beast::http::verb::get == method) || (boost::beast::http::verb::head == method))
			{
				return { .Action = Auth::Vocabulary::SCHEDULES_VIEW };
			}
			return { .Action = Auth::Vocabulary::SCHEDULES_EDIT };
		}

	private:
		std::shared_ptr<Scheduling::ControllerScheduleStore> m_Store;
		std::shared_ptr<Interfaces::ICommandDispatcher> m_Dispatcher;
		std::shared_ptr<Kernel::CommandTracker> m_CommandTracker;
		std::shared_ptr<Scheduling::SchedulerService> m_Service;
	};

	// POST /api/controller/schedules/refresh -- re-read the controller's programs by visiting a panel's
	// Program pages. Changes nothing on the controller, but it does press keys on the emulated panel,
	// so it needs schedules.edit. 200 queued, 409 panel busy, 503 no panel can do it.
	class WebRoute_ControllerSchedulesRefresh : public Interfaces::IWebRoute<CONTROLLER_SCHEDULES_REFRESH_ROUTE_URL>
	{
	public:
		explicit WebRoute_ControllerSchedulesRefresh(std::shared_ptr<Interfaces::ICommandDispatcher> dispatcher = {},
			std::shared_ptr<Kernel::CommandTracker> command_tracker = {});
		~WebRoute_ControllerSchedulesRefresh() override = default;

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SCHEDULES_EDIT };
		}

	private:
		std::shared_ptr<Interfaces::ICommandDispatcher> m_Dispatcher;
		std::shared_ptr<Kernel::CommandTracker> m_CommandTracker;
	};

}
// namespace AqualinkAutomate::HTTP
