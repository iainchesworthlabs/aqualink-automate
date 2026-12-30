#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/icommanddispatcher.h"
#include "interfaces/iwebroute.h"
#include "kernel/command_tracker.h"
#include "kernel/data_hub.h"
#include "kernel/hub_locator.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char EQUIPMENT_CHEMISTRY_CONTROLLER_ROUTE_URL[] = "/api/equipment/chemistry/controller";

	// GET  -> the settings of the chemistry controller (a ChemLink), the values that the panel accepts,
	//         and if the app can change them now.
	// POST -> {"orp":{"setpoint_mv":700},"ph":{"setpoint":7.6}} changes these settings only.
	class WebRoute_Equipment_ChemistryController : public Interfaces::IWebRoute<EQUIPMENT_CHEMISTRY_CONTROLLER_ROUTE_URL>
	{
	public:
		explicit WebRoute_Equipment_ChemistryController(Kernel::HubLocator& hub_locator);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb method) const override
		{
			const bool only_reads = (boost::beast::http::verb::get == method) || (boost::beast::http::verb::head == method);
			return { .Action = only_reads ? Auth::Vocabulary::EQUIPMENT_VIEW : Auth::Vocabulary::EQUIPMENT_CONTROL_CHLORINATOR };
		}

	private:
		HTTP::Response HandleGet(const HTTP::Request& req) const;
		HTTP::Response HandlePost(const HTTP::Request& req) const;

		std::shared_ptr<Interfaces::ICommandDispatcher> m_CommandDispatcher;
		std::shared_ptr<Kernel::CommandTracker> m_CommandTracker;
		std::shared_ptr<Kernel::DataHub> m_DataHub;
	};
}
// namespace AqualinkAutomate::HTTP
