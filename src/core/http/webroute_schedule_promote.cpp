#include <algorithm>
#include <optional>
#include <source_location>
#include <string>
#include <utility>
#include <vector>

#include <boost/url/parse.hpp>
#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/responses/response_405.h"
#include "http/server/responses/response_503.h"
#include "http/server/server_fields.h"
#include "http/server/server_types.h"
#include "http/webroute_command_helpers.h"
#include "http/webroute_schedule_promote.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/command_tracker.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "scheduling/controller_schedule.h"
#include "scheduling/promotion_constraints.h"
#include "scheduling/schedule.h"
#include "scheduling/schedule_handover.h"
#include "scheduling/scheduler_service.h"

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		// The {uuid} in /api/schedules/{uuid}/promote is the segment before the trailing "promote".
		std::optional<std::string> UuidSegment(const HTTP::Request& req)
		{
			auto url = boost::urls::parse_origin_form(req.target());
			if (!url.has_value()) { return std::nullopt; }
			std::vector<std::string> segments(url->segments().begin(), url->segments().end());
			if (segments.size() < 2) { return std::nullopt; }
			const std::string uuid = segments[segments.size() - 2];
			if (uuid.empty()) { return std::nullopt; }
			return uuid;
		}

		HTTP::Response ConflictResponse(const HTTP::Request& req, const std::string& reason)
		{
			return MakeJsonResponse(req, HTTP::Status::conflict, nlohmann::json{ { "status", "rejected" }, { "reason", reason } }.dump());
		}

		struct PromotionPair
		{
			std::string on_uuid;
			std::string off_uuid;
			Scheduling::ControllerSchedule program;
		};

		// Find the schedule that completes `primary` into an on/off span. With several on/off pairs
		// for one device, the shortest span is the one the two schedules make in practice.
		std::optional<PromotionPair> FindPair(const Scheduling::Schedule& primary, const std::vector<Scheduling::Schedule>& all, Scheduling::ScheduleHandover* handover)
		{
			constexpr int MINUTES_PER_DAY{ 24 * 60 };
			const bool primary_is_on = (Scheduling::ActionType::ButtonOn == primary.action.type);

			std::optional<PromotionPair> best;
			int best_length{ MINUTES_PER_DAY };
			for (const auto& other : all)
			{
				if (!other.enabled || (other.uuid == primary.uuid) || ((nullptr != handover) && handover->IsAwaiting(other.uuid)))
				{
					continue;
				}

				const auto& on_schedule = primary_is_on ? primary : other;
				const auto& off_schedule = primary_is_on ? other : primary;
				std::string error;
				auto program = Scheduling::BuildPromotionCandidate(on_schedule, off_schedule, error);
				if (!program.has_value())
				{
					continue;
				}

				const int length = (((off_schedule.hour - on_schedule.hour) * 60) + (off_schedule.minute - on_schedule.minute) + MINUTES_PER_DAY) % MINUTES_PER_DAY;
				if (length < best_length)
				{
					best_length = length;
					best = PromotionPair{ on_schedule.uuid, off_schedule.uuid, std::move(*program) };
				}
			}
			return best;
		}
	}
	// unnamed namespace

	WebRoute_SchedulePromote::WebRoute_SchedulePromote(std::shared_ptr<Scheduling::SchedulerService> service,
		std::shared_ptr<Interfaces::ICommandDispatcher> dispatcher,
		std::shared_ptr<Scheduling::ControllerScheduleStore> store,
		std::shared_ptr<Scheduling::ScheduleHandover> handover,
		std::shared_ptr<Kernel::CommandTracker> command_tracker) :
		m_Service(std::move(service)),
		m_Dispatcher(std::move(dispatcher)),
		m_Store(std::move(store)),
		m_Handover(std::move(handover)),
		m_CommandTracker(std::move(command_tracker))
	{
	}

	HTTP::Response WebRoute_SchedulePromote::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_SchedulePromote::OnRequest", std::source_location::current());

		if (!m_Service)
		{
			return HTTP::Responses::Response_503(req);
		}
		if (req.method() != HTTP::Verbs::post)
		{
			return HTTP::Responses::Response_405(req);
		}
		if (auto err = RequireCommandDispatcher(req, m_Dispatcher); err.has_value())
		{
			return std::move(*err);
		}

		const auto uuid = UuidSegment(req);
		if (!uuid.has_value())
		{
			return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "missing schedule uuid");
		}

		const auto primary = m_Service->Get(*uuid);
		if (!primary.has_value())
		{
			return MakeResponse(req, HTTP::Status::not_found, ContentTypes::TEXT_PLAIN, "unknown schedule");
		}

		// Only a button on/off point can be half of a controller span.
		if (!Scheduling::IsControllerRepresentableAction(primary->action.type))
		{
			return MakeResponse(req, HTTP::Status::unprocessable_entity, ContentTypes::TEXT_PLAIN,
				"only button_on / button_off schedules can be promoted to the controller");
		}

		// The controller only has weekly programs, with no conditions and one action.
		if (!Scheduling::FitsControllerProgram(*primary))
		{
			return MakeResponse(req, HTTP::Status::unprocessable_entity, ContentTypes::TEXT_PLAIN,
				"only weekly schedules with one action and no conditions can be promoted to the controller");
		}

		// A program on the controller is always active, so promoting a disabled schedule would start it.
		if (!primary->enabled)
		{
			return MakeResponse(req, HTTP::Status::unprocessable_entity, ContentTypes::TEXT_PLAIN,
				"a disabled schedule cannot be promoted; enable it first");
		}

		// Its two halves are removed when the controller confirms, so neither may be promoted again.
		if (m_Handover && m_Handover->IsAwaiting(primary->uuid))
		{
			return ConflictResponse(req, "promotion_pending");
		}

		const auto pair = FindPair(*primary, m_Service->List(), m_Handover.get());
		if (!pair.has_value())
		{
			return MakeResponse(req, HTTP::Status::unprocessable_entity, ContentTypes::TEXT_PLAIN,
				"no complementary on/off schedule on the same target and days to form a span");
		}
		const auto& candidate = pair->program;

		// Confirm the controller can represent the span; if not, explain why with blocker codes.
		if (const auto feasibility = Scheduling::CheckControllerCandidate(candidate); !feasibility.promotable)
		{
			nlohmann::json blockers = nlohmann::json::array();
			for (const auto blocker : feasibility.blockers)
			{
				blockers.push_back(std::string{ Scheduling::PromotionBlockerToString(blocker) });
			}
			nlohmann::json body{
				{ "error", "the paired span is not representable on the controller" },
				{ "blockers", std::move(blockers) },
			};
			return MakeJsonResponse(req, HTTP::Status::bad_request, body.dump());
		}

		// An identical program would make the confirmation meaningless. Leave the app schedules alone
		// and let the user decide which copy to delete.
		if (m_Store && std::ranges::any_of(m_Store->List(), [&candidate](const Scheduling::ControllerSchedule& entry) { return Scheduling::IsSameProgram(entry, candidate); }))
		{
			return ConflictResponse(req, "already_on_controller");
		}

		const auto result = m_Dispatcher->CreateControllerProgram(candidate);
		if (m_Handover && (Interfaces::ICommandDispatcher::CommandResult::Success == result))
		{
			m_Handover->Await(pair->on_uuid, pair->off_uuid, candidate);
		}

		nlohmann::json ack{
			{ "status", (result == Interfaces::ICommandDispatcher::CommandResult::Success) ? "queued" : "rejected" },
			{ "schedule", Scheduling::ToJson(candidate) },
		};
		NoteCommandId(ack, result, m_CommandTracker);
		NoteAmbiguousName(ack, result);
		return MakeJsonResponse(req, StatusForCommandResult(result), ack.dump());
	}

}
// namespace AqualinkAutomate::HTTP
