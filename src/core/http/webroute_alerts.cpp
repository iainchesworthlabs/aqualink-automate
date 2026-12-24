#include <algorithm>
#include <cstdint>
#include <limits>
#include <source_location>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "history/history_service.h"
#include "http/server/make_response.h"
#include "http/server/parse_query_string.h"
#include "http/server/responses/response_405.h"
#include "http/webroute_alerts.h"
#include "kernel/equipment_hub.h"
#include "kernel/hub_locator.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{
	namespace
	{
		constexpr std::int64_t DEFAULT_LIMIT = 50;
		constexpr std::int64_t MAX_LIMIT = 200;

		std::string_view StateName(History::HistoryService::AlertState state)
		{
			using enum History::HistoryService::AlertState;
			switch (state)
			{
			case Raised:  return "raised";
			case Cleared: return "cleared";
			default:      return "unknown";
			}
		}
	}
	// unnamed namespace

	WebRoute_Alerts::WebRoute_Alerts(Kernel::HubLocator& hub_locator, std::shared_ptr<History::HistoryService> service) :
		m_EquipmentHub(hub_locator.Find<Kernel::EquipmentHub>()),
		m_Service(std::move(service))
	{
	}

	HTTP::Response WebRoute_Alerts::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Alerts::OnRequest", std::source_location::current());

		if (HTTP::Verbs::get != req.method())
		{
			return HTTP::Responses::Response_405(req);
		}

		nlohmann::json active = nlohmann::json::array();
		if (m_EquipmentHub)
		{
			for (const auto& [condition, alert] : m_EquipmentHub->ActiveAlerts())
			{
				active.push_back({
					{ "condition", condition },
					{ "ts", alert.ts },
					{ "detail", alert.detail },
					{ "params", alert.params },
				});
			}
		}

		nlohmann::json events = nlohmann::json::array();
		if (m_Service)
		{
			const auto limit = std::clamp<std::int64_t>(HTTP::ParseQueryInt64(req, "limit").value_or(DEFAULT_LIMIT), 1, MAX_LIMIT);
			const auto before = HTTP::ParseQueryInt64(req, "before").value_or(std::numeric_limits<std::int64_t>::max());

			for (const auto& event : m_Service->ListAlerts(before, static_cast<int>(limit)))
			{
				events.push_back({
					{ "condition", event.condition },
					{ "state", StateName(event.state) },
					{ "raised_ts", event.raised_ts },
					{ "cleared_ts", event.cleared_ts.has_value() ? nlohmann::json(event.cleared_ts.value()) : nlohmann::json(nullptr) },
					{ "detail", event.detail },
					{ "params", event.params },
				});
			}
		}

		const nlohmann::json body = {
			{ "active", std::move(active) },
			{ "history_enabled", static_cast<bool>(m_Service) },
			{ "events", std::move(events) },
		};

		return MakeJsonResponse(req, HTTP::Status::ok, body.dump());
	}

}
// namespace AqualinkAutomate::HTTP
