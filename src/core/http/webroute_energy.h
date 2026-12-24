#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::Energy
{
	class EnergyService;
}

namespace AqualinkAutomate::HTTP
{
	inline constexpr char ENERGY_ROUTE_URL[] = "/api/energy";

	// GET /api/energy?from=YYYY-MM-DD&to=YYYY-MM-DD -> the known devices with their rated
	// power, and daily energy and cost. The dates are local and inclusive; the default is
	// the last 30 days. 503 when history is disabled (service null), 400 for a malformed
	// or reversed range, 405 for other verbs. The rated power and tariff are system
	// preferences, set through PUT /api/preferences.
	class WebRoute_Energy : public Interfaces::IWebRoute<ENERGY_ROUTE_URL>
	{
	public:
		explicit WebRoute_Energy(std::shared_ptr<Energy::EnergyService> service);
		~WebRoute_Energy() override = default;

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::EQUIPMENT_VIEW };
		}

	private:
		std::shared_ptr<Energy::EnergyService> m_Service;
	};

}
// namespace AqualinkAutomate::HTTP
