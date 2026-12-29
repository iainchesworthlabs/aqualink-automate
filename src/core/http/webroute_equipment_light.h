#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>
#include <nlohmann/json_fwd.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/icommanddispatcher.h"
#include "interfaces/iwebroute.h"
#include "kernel/command_tracker.h"
#include "kernel/hub_locator.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char EQUIPMENT_LIGHT_ROUTE_URL[] = "/api/equipment/lights/{light_id}";

	// POST sets the level of a dimmer or the colour of a colour light. The body has one of:
	//   { "brightness_percent": 0 to 100 }
	//   { "light_pattern": one of the names in light_patterns }
	class WebRoute_Equipment_Light : public Interfaces::IWebRoute<EQUIPMENT_LIGHT_ROUTE_URL>
	{
	public:
		explicit WebRoute_Equipment_Light(Kernel::HubLocator& hub_locator);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		// A light is an auxiliary, so a person needs the same permission as to switch it.
		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb method) const override
		{
			if ((boost::beast::http::verb::get == method) || (boost::beast::http::verb::head == method))
			{
				return { .Action = Auth::Vocabulary::EQUIPMENT_VIEW };
			}

			return { .Action = Auth::Vocabulary::EQUIPMENT_CONTROL_AUX, .ResourceKind = "aux" };
		}

	private:
		HTTP::Response HandleLightCommand(const HTTP::Request& req, const nlohmann::json& payload) const;

		std::shared_ptr<Interfaces::ICommandDispatcher> m_CommandDispatcher{ nullptr };
		std::shared_ptr<Kernel::CommandTracker> m_CommandTracker{ nullptr };
	};

}
// namespace AqualinkAutomate::HTTP
