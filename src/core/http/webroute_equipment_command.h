#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/iwebroute.h"
#include "kernel/command_tracker.h"
#include "kernel/hub_locator.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char EQUIPMENT_COMMAND_ROUTE_URL[] = "/api/equipment/commands/{command_id}";

	// GET reports what became of an accepted command: the `command_id` in the response to a command
	// route. 404 when the id is unknown, which includes a command that is too old to be remembered
	// and one from before a restart.
	class WebRoute_Equipment_Command : public Interfaces::IWebRoute<EQUIPMENT_COMMAND_ROUTE_URL>
	{
	public:
		explicit WebRoute_Equipment_Command(Kernel::HubLocator& hub_locator);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::EQUIPMENT_VIEW };
		}

	private:
		std::shared_ptr<Kernel::CommandTracker> m_CommandTracker{ nullptr };
	};

}
// namespace AqualinkAutomate::HTTP
