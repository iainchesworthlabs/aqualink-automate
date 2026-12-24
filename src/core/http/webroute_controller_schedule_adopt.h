#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::Kernel { class CommandTracker; class DataHub; }
namespace AqualinkAutomate::Interfaces { class ICommandDispatcher; }
namespace AqualinkAutomate::Scheduling { class ControllerScheduleStore; class SchedulerService; }

namespace AqualinkAutomate::HTTP
{
	inline constexpr char CONTROLLER_SCHEDULE_ADOPT_ROUTE_URL[] = "/api/controller/schedules/{id}/adopt";

	// POST /api/controller/schedules/{id}/adopt -- move a controller program into the app. The
	// program becomes an ON and an OFF app schedule; once both are on disk the controller's copy is
	// deleted (async, via the ControllerScheduleWriter). If the delete is not accepted the two app
	// schedules are removed again, so the move happens in full or not at all. 200 delete queued,
	// 404 unknown id, 409 panel busy, 422 the program has no on/off span, 403 not entitled to the
	// action, 500 the app schedules could not be saved, 503 no scheduler/store/dispatcher/panel.
	class WebRoute_ControllerScheduleAdopt : public Interfaces::IWebRoute<CONTROLLER_SCHEDULE_ADOPT_ROUTE_URL>
	{
	public:
		explicit WebRoute_ControllerScheduleAdopt(std::shared_ptr<Scheduling::ControllerScheduleStore> store,
			std::shared_ptr<Scheduling::SchedulerService> service,
			std::shared_ptr<Interfaces::ICommandDispatcher> dispatcher = {},
			std::shared_ptr<Kernel::DataHub> data_hub = {},
			std::shared_ptr<Kernel::CommandTracker> command_tracker = {});
		~WebRoute_ControllerScheduleAdopt() override = default;

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SCHEDULES_EDIT };
		}

	private:
		std::shared_ptr<Scheduling::ControllerScheduleStore> m_Store;
		std::shared_ptr<Scheduling::SchedulerService> m_Service;
		std::shared_ptr<Interfaces::ICommandDispatcher> m_Dispatcher;
		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::shared_ptr<Kernel::CommandTracker> m_CommandTracker;
	};

}
// namespace AqualinkAutomate::HTTP
