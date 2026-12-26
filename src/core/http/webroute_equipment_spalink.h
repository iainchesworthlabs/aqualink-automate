#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>
#include <nlohmann/json.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/ispasideremotecontroller.h"
#include "interfaces/iwebroute.h"
#include "kernel/data_hub.h"
#include "kernel/hub_locator.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char EQUIPMENT_SPA_LINK_ROUTE_URL[] = "/api/equipment/spa-link";

	// GET  -> the functions of the Spa Link buttons, as the panel showed them last, and the progress of
	//         a read or a change.
	// POST -> {"action":"read"} reads the buttons and the possible functions from the panel;
	//         {"action":"assign","buttons":[{"button":<n>,"function":<s>}]} gives new functions to them.
	class WebRoute_Equipment_SpaLink : public Interfaces::IWebRoute<EQUIPMENT_SPA_LINK_ROUTE_URL>
	{
	public:
		explicit WebRoute_Equipment_SpaLink(Kernel::HubLocator& hub_locator);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb method) const override
		{
			const bool only_reads = (boost::beast::http::verb::get == method) || (boost::beast::http::verb::head == method);
			return { .Action = only_reads ? Auth::Vocabulary::EQUIPMENT_VIEW : Auth::Vocabulary::EQUIPMENT_CONTROL_SPASIDE };
		}

	private:
		HTTP::Response HandlePost(const HTTP::Request& req) const;
		nlohmann::json BuildState() const;

		std::shared_ptr<Interfaces::ISpasideRemoteController> m_Controller;   // nullptr without a Jandy bus
		std::shared_ptr<Kernel::DataHub> m_DataHub;
	};
}
// namespace AqualinkAutomate::HTTP
