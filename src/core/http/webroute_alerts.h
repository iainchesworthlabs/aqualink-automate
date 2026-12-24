#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::History
{
	class HistoryService;
}

namespace AqualinkAutomate::Kernel
{
	class EquipmentHub;
	class HubLocator;
}

namespace AqualinkAutomate::HTTP
{
	inline constexpr char ALERTS_ROUTE_URL[] = "/api/alerts";

	// Alerts read API.
	//   GET /api/alerts?limit=<n>&before=<unix seconds>
	// Returns the alerts that are raised now and, when a history database is
	// configured, the most recent recorded alerts, newest first. Without a history
	// database `history_enabled` is false and `events` is empty: the active alerts
	// are still useful, so this is not a 503.
	class WebRoute_Alerts : public Interfaces::IWebRoute<ALERTS_ROUTE_URL>
	{
	public:
		WebRoute_Alerts(Kernel::HubLocator& hub_locator, std::shared_ptr<History::HistoryService> service);
		~WebRoute_Alerts() override = default;

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::EQUIPMENT_VIEW };
		}

	private:
		std::shared_ptr<Kernel::EquipmentHub> m_EquipmentHub;
		std::shared_ptr<History::HistoryService> m_Service;
	};

}
// namespace AqualinkAutomate::HTTP
