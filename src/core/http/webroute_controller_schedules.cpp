#include <optional>
#include <source_location>
#include <string>

#include <boost/url/parse.hpp>
#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/responses/response_405.h"
#include "http/server/responses/response_503.h"
#include "http/server/server_fields.h"
#include "http/server/server_types.h"
#include "http/webroute_command_helpers.h"
#include "http/webroute_controller_schedules.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/command_tracker.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "scheduling/controller_schedule.h"
#include "scheduling/filtration_keeper.h"
#include "scheduling/promotion_constraints.h"
#include "scheduling/scheduler_service.h"
#include "utility/case_insensitive_comparision.h"

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		std::optional<std::string> LastPathSegment(const HTTP::Request& req)
		{
			auto url = boost::urls::parse_origin_form(req.target());
			if (!url.has_value()) { return std::nullopt; }
			auto segments = url->segments();
			if (segments.empty()) { return std::nullopt; }
			auto it = segments.end();
			--it;
			std::string last(*it);
			if (last.empty()) { return std::nullopt; }
			return last;
		}

		// A 400 body listing why a candidate cannot be represented on the controller.
		HTTP::Response NotRepresentableResponse(const HTTP::Request& req, const Scheduling::PromotionResult& feasibility)
		{
			nlohmann::json blockers = nlohmann::json::array();
			for (const auto blocker : feasibility.blockers)
			{
				blockers.push_back(std::string{ Scheduling::PromotionBlockerToString(blocker) });
			}
			nlohmann::json body{
				{ "error", "program is not representable on the controller" },
				{ "blockers", std::move(blockers) },
			};
			return MakeJsonResponse(req, HTTP::Status::bad_request, body.dump());
		}

		// The optional "filtration_run" of a program body. Any other type than a boolean counts as absent.
		std::optional<bool> RequestedFiltrationRun(const nlohmann::json& body)
		{
			const auto value = body.find("filtration_run");
			return ((value != body.end()) && value->is_boolean()) ? std::make_optional(value->get<bool>()) : std::nullopt;
		}
	}

	//-------------------------------------------------------------------------
	// Collection: GET list + POST create
	//-------------------------------------------------------------------------
	WebRoute_ControllerSchedules::WebRoute_ControllerSchedules(std::shared_ptr<Scheduling::ControllerScheduleStore> store,
		std::shared_ptr<Interfaces::ICommandDispatcher> dispatcher,
		std::shared_ptr<Kernel::CommandTracker> command_tracker,
		std::shared_ptr<Scheduling::SchedulerService> service,
		std::shared_ptr<const Scheduling::FiltrationKeeper> keeper) :
		m_Store(std::move(store)),
		m_Dispatcher(std::move(dispatcher)),
		m_CommandTracker(std::move(command_tracker)),
		m_Service(std::move(service)),
		m_Keeper(std::move(keeper))
	{
	}

	HTTP::Response WebRoute_ControllerSchedules::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_ControllerSchedules::OnRequest", std::source_location::current());

		if (!m_Store)
		{
			return HTTP::Responses::Response_503(req);
		}

		switch (req.method())
		{
		case HTTP::Verbs::get:
		{
			nlohmann::json arr = nlohmann::json::array();
			for (const auto& schedule : m_Store->List())
			{
				auto entry = Scheduling::ToJson(schedule);
				entry["filtration_run"] = m_Service && m_Service->IsFiltrationRun(schedule);
				arr.push_back(std::move(entry));
			}

			// Nothing read yet and no panel to read from: say so, rather than leave the UI waiting.
			auto status = m_Store->Status();
			if ((Scheduling::ControllerScheduleStatus::PendingCapture == status) && m_Dispatcher && !m_Dispatcher->HasControllerProgramSource())
			{
				status = Scheduling::ControllerScheduleStatus::Unsupported;
			}

			nlohmann::json body{
				{ "status", std::string{ Scheduling::ControllerScheduleStatusToString(status) } },
				{ "active_group", m_Store->ActiveGroup() },
				{ "revision", m_Store->Revision() },
				{ "reading", m_Dispatcher && m_Dispatcher->IsReadingControllerPrograms() },
				{ "unread_programs", m_Store->Unread() },
				{ "auto_switch", m_Store->AutoSwitch().has_value() ? nlohmann::json(*m_Store->AutoSwitch()) : nlohmann::json(nullptr) },
				{ "schedules", std::move(arr) },
				{ "filtration", {
					{ "pumps", m_Keeper ? m_Keeper->PumpNames() : std::vector<std::string>{} },
					{ "program_id", m_Keeper ? m_Keeper->ProgramId() : std::string{} },
					{ "status", std::string{ Scheduling::FiltrationStatusToString(m_Keeper ? m_Keeper->CurrentStatus() : Scheduling::FiltrationKeeper::Status::Idle) } },
					{ "restarts", m_Keeper ? m_Keeper->Restarts() : 0 },
				} },
			};
			return MakeJsonResponse(req, HTTP::Status::ok, body.dump());
		}

		case HTTP::Verbs::post:
		{
			if (auto err = RequireCommandDispatcher(req, m_Dispatcher); err.has_value())
			{
				return std::move(*err);
			}

			nlohmann::json body;
			if (auto err = ParseJsonObjectBody(req, body); err.has_value())
			{
				return std::move(*err);
			}

			std::string parse_error;
			auto schedule = Scheduling::ControllerScheduleFromJson(body, parse_error);
			if (!schedule.has_value())
			{
				return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, parse_error);
			}

			// Reject up front with the specific blocker codes (rather than a generic 400 from the
			// device) so the UI can explain exactly why a program cannot be promoted/created.
			if (const auto feasibility = Scheduling::CheckControllerCandidate(*schedule); !feasibility.promotable)
			{
				return NotRepresentableResponse(req, feasibility);
			}

			// The write is asynchronous (queued as a page-navigation goal); Success == accepted.
			const auto result = m_Dispatcher->CreateControllerProgram(*schedule);
			if (const auto is_filtration_run = RequestedFiltrationRun(body); m_Service && is_filtration_run.has_value() && (Interfaces::ICommandDispatcher::CommandResult::Success == result))
			{
				m_Service->SetFiltrationRun(*schedule, *is_filtration_run);
			}
			nlohmann::json ack{
				{ "status", (result == Interfaces::ICommandDispatcher::CommandResult::Success) ? "queued" : "rejected" },
				{ "schedule", Scheduling::ToJson(*schedule) },
			};
			NoteCommandId(ack, result, m_CommandTracker);
			NoteAmbiguousName(ack, result);
			return MakeJsonResponse(req, StatusForCommandResult(result), ack.dump());
		}

		default:
			return HTTP::Responses::Response_405(req);
		}
	}

	//-------------------------------------------------------------------------
	// Item: DELETE /api/controller/schedules/{id}
	//-------------------------------------------------------------------------
	WebRoute_ControllerSchedule::WebRoute_ControllerSchedule(std::shared_ptr<Scheduling::ControllerScheduleStore> store,
		std::shared_ptr<Interfaces::ICommandDispatcher> dispatcher,
		std::shared_ptr<Kernel::CommandTracker> command_tracker,
		std::shared_ptr<Scheduling::SchedulerService> service) :
		m_Store(std::move(store)),
		m_Dispatcher(std::move(dispatcher)),
		m_CommandTracker(std::move(command_tracker)),
		m_Service(std::move(service))
	{
	}

	HTTP::Response WebRoute_ControllerSchedule::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_ControllerSchedule::OnRequest", std::source_location::current());

		if (!m_Store)
		{
			return HTTP::Responses::Response_503(req);
		}

		const auto id = LastPathSegment(req);
		if (!id.has_value())
		{
			return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "missing program id");
		}

		// Both DELETE and PUT act on an existing program, resolved by id against the read snapshot.
		if ((HTTP::Verbs::delete_ != req.method()) && (HTTP::Verbs::put != req.method()))
		{
			return HTTP::Responses::Response_405(req);
		}

		if (auto err = RequireCommandDispatcher(req, m_Dispatcher); err.has_value())
		{
			return std::move(*err);
		}

		// Resolve the id against the current read snapshot to get the full existing program.
		const Scheduling::ControllerSchedule* found = nullptr;
		for (const auto& schedule : m_Store->List())
		{
			if (schedule.id == *id) { found = &schedule; break; }
		}
		if (nullptr == found)
		{
			return MakeResponse(req, HTTP::Status::not_found, ContentTypes::TEXT_PLAIN, "unknown controller program");
		}

		if (HTTP::Verbs::delete_ == req.method())
		{
			const Scheduling::ControllerSchedule deleted = *found;
			const auto result = m_Dispatcher->DeleteControllerProgram(deleted);
			if (m_Service && (Interfaces::ICommandDispatcher::CommandResult::Success == result))
			{
				m_Service->SetFiltrationRun(deleted, false);
			}
			nlohmann::json ack{ { "status", (result == Interfaces::ICommandDispatcher::CommandResult::Success) ? "queued" : "rejected" } };
			NoteCommandId(ack, result, m_CommandTracker);
			return MakeJsonResponse(req, StatusForCommandResult(result), ack.dump());
		}

		// PUT: parse the desired program from the body, gate it on controller feasibility, then edit
		// the resolved existing program in place. Copy the existing program (the store snapshot is
		// stable within this request, but the dispatch is by value).
		const Scheduling::ControllerSchedule existing = *found;

		nlohmann::json body;
		if (auto err = ParseJsonObjectBody(req, body); err.has_value())
		{
			return std::move(*err);
		}

		std::string parse_error;
		auto desired = Scheduling::ControllerScheduleFromJson(body, parse_error);
		if (!desired.has_value())
		{
			return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, parse_error);
		}

		if (const auto feasibility = Scheduling::CheckControllerCandidate(*desired); !feasibility.promotable)
		{
			return NotRepresentableResponse(req, feasibility);
		}

		// A panel edits a program in place on its equipment; it cannot move it to another one.
		if (!Utility::EqualsCaseInsensitive(existing.target, desired->target))
		{
			return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN,
				"target cannot be changed by an edit; delete the program and create a new one");
		}

		const bool is_filtration_run = m_Service && RequestedFiltrationRun(body).value_or(m_Service->IsFiltrationRun(existing));
		if (Scheduling::IsSameProgram(existing, *desired) && m_Service && (is_filtration_run != m_Service->IsFiltrationRun(existing)))
		{
			// Only the mark changes. The app stores it, so the panel has nothing to do.
			if (!m_Service->SetFiltrationRun(existing, is_filtration_run))
			{
				return MakeResponse(req, HTTP::Status::internal_server_error, ContentTypes::TEXT_PLAIN, "failed to save the schedules file");
			}
			return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "status", "saved" }, { "schedule", Scheduling::ToJson(existing) } }.dump());
		}

		const auto result = m_Dispatcher->EditControllerProgram(existing, *desired);
		if (m_Service && (Interfaces::ICommandDispatcher::CommandResult::Success == result))
		{
			// The mark of the old times stays until the user removes it, in case the panel cannot make the change.
			m_Service->SetFiltrationRun(*desired, is_filtration_run);
		}
		nlohmann::json ack{
			{ "status", (result == Interfaces::ICommandDispatcher::CommandResult::Success) ? "queued" : "rejected" },
			{ "schedule", Scheduling::ToJson(*desired) },
		};
		NoteCommandId(ack, result, m_CommandTracker);
		return MakeJsonResponse(req, StatusForCommandResult(result), ack.dump());
	}

	//-------------------------------------------------------------------------
	// Refresh: POST /api/controller/schedules/refresh
	//-------------------------------------------------------------------------
	WebRoute_ControllerSchedulesRefresh::WebRoute_ControllerSchedulesRefresh(std::shared_ptr<Interfaces::ICommandDispatcher> dispatcher,
		std::shared_ptr<Kernel::CommandTracker> command_tracker) :
		m_Dispatcher(std::move(dispatcher)),
		m_CommandTracker(std::move(command_tracker))
	{
	}

	HTTP::Response WebRoute_ControllerSchedulesRefresh::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_ControllerSchedulesRefresh::OnRequest", std::source_location::current());

		if (HTTP::Verbs::post != req.method())
		{
			return HTTP::Responses::Response_405(req);
		}
		if (auto err = RequireCommandDispatcher(req, m_Dispatcher); err.has_value())
		{
			return std::move(*err);
		}

		// One read at a time. A second request, from this browser or another one, joins the read in
		// progress. Otherwise the dispatcher could give it to another connected panel.
		if (m_Dispatcher->IsReadingControllerPrograms())
		{
			return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "status", "reading" } }.dump());
		}

		const auto result = m_Dispatcher->ReadControllerPrograms();
		nlohmann::json ack{ { "status", (result == Interfaces::ICommandDispatcher::CommandResult::Success) ? "queued" : "rejected" } };
		NoteCommandId(ack, result, m_CommandTracker);
		return MakeJsonResponse(req, StatusForCommandResult(result), ack.dump());
	}

}
// namespace AqualinkAutomate::HTTP
