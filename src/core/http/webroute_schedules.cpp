#include <optional>
#include <source_location>
#include <string>

#include <boost/url/parse.hpp>
#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/responses/response_405.h"
#include "http/server/responses/response_503.h"
#include "http/server/server_fields.h"
#include "http/server/routing/routing.h"
#include "http/server/server_types.h"
#include "http/webroute_schedules.h"
#include "kernel/data_hub.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "scheduling/schedule_authorization.h"
#include "scheduling/scheduler_service.h"

namespace AqualinkAutomate::HTTP
{
	namespace
	{
		// Last path segment, used to pull {uuid} out of /api/schedules/{uuid}.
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

		// Parse + validate a schedule from the request body. Returns nullopt and a
		// 400 response (via out-param) on any error.
		std::optional<Scheduling::Schedule> ParseScheduleBody(const HTTP::Request& req, std::string& error)
		{
			auto json = nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false);
			if (json.is_discarded())
			{
				error = "request body is not valid JSON";
				return std::nullopt;
			}
			return Scheduling::FromJson(json, error);
		}

		// Problems that need the clock or the schedule being replaced, which the parser
		// does not have. Returns a 400 response, or nullopt to proceed.
		std::optional<HTTP::Response> CheckTrigger(const HTTP::Request& req, const Scheduling::SchedulerService& service, const Scheduling::Schedule& schedule, const std::optional<Scheduling::Schedule>& existing)
		{
			// A client that predates triggers or conditions rebuilds the schedule without
			// them. Accepting that would silently turn it into a weekly schedule, or make
			// it run unconditionally.
			if (existing.has_value())
			{
				const auto json = nlohmann::json::parse(req.body());
				if (existing->trigger != Scheduling::TriggerType::Weekly && !json.contains("trigger"))
				{
					return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "trigger is required to replace a schedule that has one");
				}
				if (!existing->conditions.empty() && !json.contains("conditions"))
				{
					return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "conditions is required to replace a schedule that has them; send an empty array to remove them");
				}
			}

			if (schedule.enabled && service.IsInThePast(schedule))
			{
				return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "the date and time of a one-off schedule must be in the future");
			}

			return std::nullopt;
		}

		// D14 anti-escalation: the saving subject must be entitled to the
		// action the schedule performs.  Returns a 403 response on denial (or
		// nullopt to proceed).  A null DataHub / auth-off posture makes this a
		// no-op.  See scheduling/schedule_authorization.h.
		std::optional<HTTP::Response> AuthorizeSave(const HTTP::Request& req, const Scheduling::Schedule& schedule, const Kernel::DataHub* data_hub)
		{
			const bool auth_enabled = HTTP::Routing::GetSecurityConfig().AuthModeEnabled;

			if (!auth_enabled || (nullptr == data_hub))
			{
				return std::nullopt;
			}

			if (std::string auth_error; !Scheduling::AuthorizeScheduleAction(HTTP::Routing::CurrentSubject(), schedule, *data_hub, auth_enabled, auth_error))
			{
				return MakeResponse(req, HTTP::Status::forbidden, ContentTypes::TEXT_PLAIN, auth_error);
			}

			return std::nullopt;
		}
	}
	// unnamed namespace

	//-------------------------------------------------------------------------
	// Collection: /api/schedules
	//-------------------------------------------------------------------------
	WebRoute_Schedules::WebRoute_Schedules(std::shared_ptr<Scheduling::SchedulerService> service, std::shared_ptr<Kernel::DataHub> data_hub) :
		m_Service(std::move(service)),
		m_DataHub(std::move(data_hub))
	{
	}

	HTTP::Response WebRoute_Schedules::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Schedules::OnRequest", std::source_location::current());

		if (!m_Service)
		{
			return HTTP::Responses::Response_503(req);
		}

		switch (req.method())
		{
		case HTTP::Verbs::get:
		{
			nlohmann::json arr = nlohmann::json::array();
			for (const auto& schedule : m_Service->List())
			{
				arr.push_back(m_Service->Describe(schedule));
			}
			return MakeJsonResponse(req, HTTP::Status::ok, arr.dump());
		}

		case HTTP::Verbs::post:
		{
			std::string error;
			auto schedule = ParseScheduleBody(req, error);
			if (!schedule.has_value())
			{
				return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, error);
			}
			if (auto denial = AuthorizeSave(req, *schedule, m_DataHub.get()); denial.has_value())
			{
				return std::move(*denial);
			}
			if (auto rejection = CheckTrigger(req, *m_Service, *schedule, std::nullopt); rejection.has_value())
			{
				return std::move(*rejection);
			}
			auto created = m_Service->Create(std::move(*schedule));
			return MakeJsonResponse(req, HTTP::Status::created, m_Service->Describe(created).dump());
		}

		default:
			return HTTP::Responses::Response_405(req);
		}
	}

	//-------------------------------------------------------------------------
	// Item: /api/schedules/{uuid}
	//-------------------------------------------------------------------------
	WebRoute_Schedule::WebRoute_Schedule(std::shared_ptr<Scheduling::SchedulerService> service, std::shared_ptr<Kernel::DataHub> data_hub) :
		m_Service(std::move(service)),
		m_DataHub(std::move(data_hub))
	{
	}

	HTTP::Response WebRoute_Schedule::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Schedule::OnRequest", std::source_location::current());

		if (!m_Service)
		{
			return HTTP::Responses::Response_503(req);
		}

		auto uuid = LastPathSegment(req);
		if (!uuid.has_value())
		{
			return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "missing schedule uuid");
		}

		switch (req.method())
		{
		case HTTP::Verbs::get:
		{
			if (auto schedule = m_Service->Get(*uuid); schedule.has_value())
			{
				return MakeJsonResponse(req, HTTP::Status::ok, m_Service->Describe(*schedule).dump());
			}
			return MakeResponse(req, HTTP::Status::not_found, ContentTypes::TEXT_PLAIN, "unknown schedule");
		}

		case HTTP::Verbs::put:
		{
			std::string error;
			auto schedule = ParseScheduleBody(req, error);
			if (!schedule.has_value())
			{
				return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, error);
			}
			if (auto denial = AuthorizeSave(req, *schedule, m_DataHub.get()); denial.has_value())
			{
				return std::move(*denial);
			}
			if (auto rejection = CheckTrigger(req, *m_Service, *schedule, m_Service->Get(*uuid)); rejection.has_value())
			{
				return std::move(*rejection);
			}
			if (!m_Service->Replace(*uuid, std::move(*schedule)))
			{
				return MakeResponse(req, HTTP::Status::not_found, ContentTypes::TEXT_PLAIN, "unknown schedule");
			}
			auto updated = m_Service->Get(*uuid);
			return MakeJsonResponse(req, HTTP::Status::ok, m_Service->Describe(*updated).dump());
		}

		case HTTP::Verbs::delete_:
		{
			if (!m_Service->Remove(*uuid))
			{
				return MakeResponse(req, HTTP::Status::not_found, ContentTypes::TEXT_PLAIN, "unknown schedule");
			}
			return MakeResponse(req, HTTP::Status::no_content, ContentTypes::TEXT_PLAIN, "");
		}

		default:
			return HTTP::Responses::Response_405(req);
		}
	}

}
// namespace AqualinkAutomate::HTTP
