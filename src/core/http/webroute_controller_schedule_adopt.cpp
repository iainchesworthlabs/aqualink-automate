#include <algorithm>
#include <optional>
#include <source_location>
#include <string>
#include <utility>
#include <vector>

#include <boost/url/parse.hpp>
#include <nlohmann/json.hpp>

#include "http/schedule_save_authorization.h"
#include "http/server/make_response.h"
#include "http/server/responses/response_405.h"
#include "http/server/responses/response_503.h"
#include "http/server/server_fields.h"
#include "http/server/server_types.h"
#include "http/webroute_command_helpers.h"
#include "http/webroute_controller_schedule_adopt.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/command_tracker.h"
#include "kernel/data_hub.h"
#include "kernel/device_graph/device_names.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "scheduling/controller_schedule.h"
#include "scheduling/promotion_constraints.h"
#include "scheduling/schedule.h"
#include "scheduling/scheduler_service.h"

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		// The {id} in /api/controller/schedules/{id}/adopt is the segment before the trailing "adopt".
		std::optional<std::string> ProgramIdSegment(const HTTP::Request& req)
		{
			auto url = boost::urls::parse_origin_form(req.target());
			if (!url.has_value()) { return std::nullopt; }
			std::vector<std::string> segments(url->segments().begin(), url->segments().end());
			if (segments.size() < 2) { return std::nullopt; }
			std::string id = segments[segments.size() - 2];
			if (id.empty()) { return std::nullopt; }
			return id;
		}
	}
	// unnamed namespace

	WebRoute_ControllerScheduleAdopt::WebRoute_ControllerScheduleAdopt(std::shared_ptr<Scheduling::ControllerScheduleStore> store,
		std::shared_ptr<Scheduling::SchedulerService> service,
		std::shared_ptr<Interfaces::ICommandDispatcher> dispatcher,
		std::shared_ptr<Kernel::DataHub> data_hub,
		std::shared_ptr<Kernel::CommandTracker> command_tracker) :
		m_Store(std::move(store)),
		m_Service(std::move(service)),
		m_Dispatcher(std::move(dispatcher)),
		m_DataHub(std::move(data_hub)),
		m_CommandTracker(std::move(command_tracker))
	{
	}

	HTTP::Response WebRoute_ControllerScheduleAdopt::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_ControllerScheduleAdopt::OnRequest", std::source_location::current());

		if (!m_Store || !m_Service)
		{
			return HTTP::Responses::Response_503(req);
		}
		if (HTTP::Verbs::post != req.method())
		{
			return HTTP::Responses::Response_405(req);
		}
		if (auto err = RequireCommandDispatcher(req, m_Dispatcher); err.has_value())
		{
			return std::move(*err);
		}

		const auto id = ProgramIdSegment(req);
		if (!id.has_value())
		{
			return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "missing program id");
		}

		const auto& programs = m_Store->List();
		const auto found = std::ranges::find(programs, *id, &Scheduling::ControllerSchedule::id);
		if (programs.end() == found)
		{
			return MakeResponse(req, HTTP::Status::not_found, ContentTypes::TEXT_PLAIN, "unknown controller program");
		}
		const Scheduling::ControllerSchedule program = *found;

		std::string error;
		auto pair = Scheduling::SplitProgram(program, error);
		if (!pair.has_value())
		{
			return MakeResponse(req, HTTP::Status::unprocessable_entity, ContentTypes::TEXT_PLAIN, error);
		}
		for (const auto* half : { &pair->on, &pair->off })
		{
			if (auto denial = AuthorizeScheduleSave(req, *half, m_DataHub.get()); denial.has_value())
			{
				return std::move(*denial);
			}
		}

		// The program has only a name, so nobody can tell which of the auxiliaries the app has to switch.
		if (m_DataHub && Kernel::IsSharedAuxillaryName(m_DataHub->Devices, program.target))
		{
			nlohmann::json answer{ { "status", "rejected" } };
			NoteAmbiguousName(answer, Interfaces::ICommandDispatcher::CommandResult::AmbiguousName);
			return MakeJsonResponse(req, HTTP::Status::unprocessable_entity, answer.dump());
		}

		// The copy comes first: the controller's program is not touched until the app has its own.
		if (!m_Service->CreatePair(pair->on, pair->off))
		{
			return MakeResponse(req, HTTP::Status::internal_server_error, ContentTypes::TEXT_PLAIN, "the app schedules could not be saved");
		}

		const auto result = m_Dispatcher->DeleteControllerProgram(program);
		if (Interfaces::ICommandDispatcher::CommandResult::Success != result)
		{
			m_Service->Remove(pair->on.uuid);
			m_Service->Remove(pair->off.uuid);
			return MakeJsonResponse(req, StatusForCommandResult(result), nlohmann::json{ { "status", "rejected" } }.dump());
		}

		nlohmann::json ack{
			{ "status", "queued" },
			{ "schedules", nlohmann::json::array({ Scheduling::ToJson(pair->on), Scheduling::ToJson(pair->off) }) },
		};
		NoteCommandId(ack, result, m_CommandTracker);
		return MakeJsonResponse(req, HTTP::Status::ok, ack.dump());
	}

}
// namespace AqualinkAutomate::HTTP
