#include <algorithm>
#include <chrono>
#include <cstdint>
#include <source_location>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "history/history_service.h"
#include "http/server/parse_query_string.h"
#include "http/server/responses/response_400.h"
#include "http/server/responses/response_404.h"
#include "http/server/responses/response_503.h"
#include "http/server/server_fields.h"
#include "http/webroute_history.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{
	namespace
	{
		constexpr int DEFAULT_MAX_POINTS = 500;
		constexpr int MAX_MAX_POINTS = 2000;

		HTTP::Response JsonResponse(const HTTP::Request& req, const nlohmann::json& body)
		{
			HTTP::Response resp{ HTTP::Status::ok, req.version() };
			resp.set(boost::beast::http::field::server, ServerFields::Server());
			resp.set(boost::beast::http::field::content_type, ContentTypes::APPLICATION_JSON);
			resp.keep_alive(req.keep_alive());
			resp.body() = body.dump();
			resp.prepare_payload();
			return resp;
		}
	}
	// unnamed namespace

	WebRoute_History::WebRoute_History(std::shared_ptr<History::HistoryService> service) :
		m_Service(std::move(service))
	{
	}

	HTTP::Response WebRoute_History::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_History::OnRequest", std::source_location::current());

		// History disabled (no --history-db) -> 503, self-describing.
		if (!m_Service)
		{
			return HTTP::Responses::Response_503(req);
		}

		auto key_query = HTTP::ParseQueryString(req, "key");

		// No key -> list all series with their metadata.
		if (!key_query.has_value())
		{
			nlohmann::json arr = nlohmann::json::array();
			for (const auto& series : m_Service->ListSeries())
			{
				arr.push_back({
					{ "key", series.key },
					{ "unit", series.unit },
					{ "label", series.label },   // friendly name for device series; "" otherwise
					{ "first_ts", series.first_ts },
					{ "last_ts", series.last_ts },
					{ "count", series.count },
					{ "last_value", series.last_value },
				});
			}
			return JsonResponse(req, arr);
		}

		const std::string key = key_query.value();
		const auto series = m_Service->FindSeries(key);
		if (!series.has_value())
		{
			return HTTP::Responses::Response_404(req);
		}

		// from/to default to a wide range so a bare key request still returns data.
		const std::int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
			std::chrono::system_clock::now().time_since_epoch()).count();
		const std::int64_t from = HTTP::ParseQueryInt64(req, "from").value_or(0);
		const std::int64_t to = HTTP::ParseQueryInt64(req, "to").value_or(now);

		if (to < from)
		{
			return HTTP::Responses::Response_400(req);
		}

		auto max_points = static_cast<int>(HTTP::ParseQueryInt64(req, "max_points").value_or(DEFAULT_MAX_POINTS));
		max_points = std::clamp(max_points, 1, MAX_MAX_POINTS);

		nlohmann::json body = {
			{ "key", key },
			{ "from", from },
			{ "to", to },
			{ "max_points", max_points },
		};

		const auto to_json = [](const std::vector<History::HistoryService::Point>& points)
			{
				nlohmann::json arr = nlohmann::json::array();
				for (const auto& point : points)
				{
					arr.push_back({ { "ts", point.ts }, { "value", point.value } });
				}
				return arr;
			};

		if (History::HistoryService::STATE_UNIT == series->unit)
		{
			const auto window = m_Service->QueryStates(key, from, to, max_points);
			body["points"] = to_json(window.transitions);
			body["initial"] = window.initial.has_value() ? nlohmann::json(window.initial.value()) : nlohmann::json(nullptr);
			body["on_seconds"] = window.on_seconds;
		}
		else
		{
			body["points"] = to_json(m_Service->QuerySeries(key, from, to, max_points));
			if (const auto summary = m_Service->SummariseSeries(key, from, to); summary.has_value())
			{
				body["summary"] = { { "min", summary->min }, { "max", summary->max }, { "avg", summary->avg } };
			}
		}
		return JsonResponse(req, body);
	}

}
// namespace AqualinkAutomate::HTTP
