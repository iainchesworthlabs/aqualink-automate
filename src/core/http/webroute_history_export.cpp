#include <chrono>
#include <format>
#include <iterator>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "history/history_service.h"
#include "http/server/make_response.h"
#include "http/server/parse_query_string.h"
#include "http/server/responses/response_400.h"
#include "http/server/responses/response_404.h"
#include "http/server/responses/response_405.h"
#include "http/server/responses/response_503.h"
#include "http/webroute_history_export.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{
	namespace
	{
		constexpr std::string_view CSV_CONTENT_TYPE = "text/csv; charset=utf-8";

		// Quote a text field. A label is free text, and a spreadsheet runs a field that
		// starts with one of these characters as a formula, so such a field gets an
		// apostrophe in front.
		std::string CsvText(std::string_view text)
		{
			std::string field = "\"";
			if (!text.empty() && std::string_view{ "=+-@\t\r" }.contains(text.front()))
			{
				field += '\'';
			}
			for (const char c : text)
			{
				if ('"' == c)
				{
					field += '"';
				}
				field += c;
			}
			field += '"';
			return field;
		}
	}
	// unnamed namespace

	WebRoute_HistoryExport::WebRoute_HistoryExport(std::shared_ptr<History::HistoryService> service, std::int64_t max_rows) :
		m_Service(std::move(service)),
		m_MaxRows(max_rows)
	{
	}

	HTTP::Response WebRoute_HistoryExport::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_HistoryExport::OnRequest", std::source_location::current());

		if (HTTP::Verbs::get != req.method())
		{
			return HTTP::Responses::Response_405(req);
		}

		if (!m_Service)
		{
			return HTTP::Responses::Response_503(req);
		}

		const std::int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
			std::chrono::system_clock::now().time_since_epoch()).count();
		const std::int64_t from = HTTP::ParseQueryInt64(req, "from").value_or(0);
		const std::int64_t to = HTTP::ParseQueryInt64(req, "to").value_or(now);
		const auto keys = HTTP::ParseQueryStrings(req, "key");
		const std::string resolution = HTTP::ParseQueryString(req, "resolution").value_or("sample");
		const bool is_hourly = ("hour" == resolution);
		if (keys.empty() || (to < from) || (!is_hourly && ("sample" != resolution)))
		{
			return HTTP::Responses::Response_400(req);
		}

		std::vector<History::HistoryService::SeriesInfo> series;
		std::int64_t row_count = 0;
		for (const auto& key : keys)
		{
			auto info = m_Service->FindSeries(key);
			if (!info.has_value())
			{
				return HTTP::Responses::Response_404(req);
			}
			row_count += is_hourly ? m_Service->CountHours(key, from, to) : m_Service->CountSamples(key, from, to);
			series.push_back(std::move(info.value()));
		}

		if (row_count > m_MaxRows)
		{
			return MakeErrorResponse(req, HTTP::Status::payload_too_large, "export_too_large",
				std::format("The export has {} rows; the limit is {}. Choose a shorter range or fewer series.", row_count, m_MaxRows),
				{ { "rows", row_count }, { "max", m_MaxRows } });
		}

		// This date format, unlike ISO 8601 with "T" and "Z", is read as a date by
		// spreadsheets.
		const auto time_field = [](std::int64_t ts)
			{
				return std::format("{:%Y-%m-%d %H:%M:%S}", std::chrono::sys_seconds{ std::chrono::seconds{ ts } });
			};

		std::string body = is_hourly ? "time_utc,series,name,min,max,avg,count,on_seconds,unit\r\n" : "time_utc,series,name,value,unit\r\n";
		for (const auto& info : series)
		{
			const std::string series_fields = std::format("{},{}", CsvText(info.key), CsvText(info.label));
			const std::string unit_field = CsvText(info.unit);
			if (!is_hourly)
			{
				m_Service->VisitSamples(info.key, from, to, [&](const History::HistoryService::Point& point)
					{
						std::format_to(std::back_inserter(body), "{},{},{},{}\r\n", time_field(point.ts), series_fields, point.value, unit_field);
					});
				continue;
			}
			m_Service->VisitHours(info.key, from, to, [&](const History::HistoryService::HourlySummary& hour)
				{
					const std::string reading_fields = hour.reading.has_value()
						? std::format("{},{},{:.4f}", hour.reading->min, hour.reading->max, hour.reading->avg)
						: ",,";
					const std::string on_field = hour.on_seconds.has_value() ? std::format("{}", hour.on_seconds.value()) : "";
					std::format_to(std::back_inserter(body), "{},{},{},{},{},{}\r\n", time_field(hour.hour), series_fields, reading_fields, hour.count, on_field, unit_field);
				});
		}

		auto resp = MakeResponse(req, HTTP::Status::ok, CSV_CONTENT_TYPE, std::move(body));
		resp.set(boost::beast::http::field::content_disposition, "attachment; filename=\"aqualink-history.csv\"");
		return resp;
	}

}
// namespace AqualinkAutomate::HTTP
