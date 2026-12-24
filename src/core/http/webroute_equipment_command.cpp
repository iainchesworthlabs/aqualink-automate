#include <optional>
#include <source_location>
#include <string>

#include <boost/url/parse.hpp>
#include <nlohmann/json.hpp>

#include "http/json/json_command_tracker.h"
#include "http/server/make_response.h"
#include "http/server/responses/response_405.h"
#include "http/webroute_equipment_command.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{
	namespace
	{
		std::optional<Kernel::TrackedCommand> FindRequestedCommand(const HTTP::Request& req, const std::shared_ptr<Kernel::CommandTracker>& tracker)
		{
			const auto url = boost::urls::parse_origin_form(req.target());
			if ((nullptr == tracker) || !url.has_value() || url->segments().empty())
			{
				return std::nullopt;
			}

			return tracker->Find(std::string{ *(--url->segments().end()) });
		}
	}
	// unnamed namespace

	WebRoute_Equipment_Command::WebRoute_Equipment_Command(Kernel::HubLocator& hub_locator) :
		m_CommandTracker(hub_locator.TryFind<Kernel::CommandTracker>())
	{
	}

	HTTP::Response WebRoute_Equipment_Command::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Equipment_Command::OnRequest", std::source_location::current());

		if (HTTP::Verbs::get != req.method())
		{
			return HTTP::Responses::Response_405(req);
		}

		const auto command = FindRequestedCommand(req, m_CommandTracker);
		if (!command.has_value())
		{
			return MakeErrorResponse(req, HTTP::Status::not_found, "unknown_command", "No command with this id is remembered");
		}

		return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json(*command).dump());
	}

}
// namespace AqualinkAutomate::HTTP
