#pragma once

#include <cstdint>
#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::History
{
	class HistoryService;
}

namespace AqualinkAutomate::HTTP
{
	inline constexpr char HISTORY_EXPORT_ROUTE_URL[] = "/api/history/export";

	// GET /api/history/export?key=<k>[&key=<k>...]&from&to[&resolution=hour] -> the stored
	// samples, or the hourly summaries, as CSV.
	// Returns 503 when history is disabled, 404 for an unknown key, 400 for a missing key,
	// a bad range or an unknown resolution, and 413 when the export would have more than max_rows rows: the
	// request runs on the main loop, so its duration has to be bounded.
	class WebRoute_HistoryExport : public Interfaces::IWebRoute<HISTORY_EXPORT_ROUTE_URL>
	{
	public:
		static constexpr std::int64_t DEFAULT_MAX_ROWS = 200'000;

		explicit WebRoute_HistoryExport(std::shared_ptr<History::HistoryService> service, std::int64_t max_rows = DEFAULT_MAX_ROWS);
		~WebRoute_HistoryExport() override = default;

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::EQUIPMENT_VIEW };
		}

	private:
		std::shared_ptr<History::HistoryService> m_Service;
		std::int64_t m_MaxRows;
	};

}
// namespace AqualinkAutomate::HTTP
