#include <string>

#include "http/schedule_save_authorization.h"
#include "http/server/make_response.h"
#include "http/server/routing/routing.h"
#include "http/server/server_fields.h"
#include "kernel/data_hub.h"
#include "scheduling/schedule_authorization.h"

namespace AqualinkAutomate::HTTP
{

	std::optional<HTTP::Response> AuthorizeScheduleSave(const HTTP::Request& req, const Scheduling::Schedule& schedule, const Kernel::DataHub* data_hub)
	{
		const bool auth_enabled = HTTP::Routing::GetSecurityConfig().AuthModeEnabled;

		if (!auth_enabled || (nullptr == data_hub))
		{
			return std::nullopt;
		}

		if (std::string auth_error; !Scheduling::AuthorizeScheduleAction(HTTP::Routing::CurrentSubject(), schedule, *data_hub, auth_enabled, auth_error))
		{
			return MakeResponse(req, HTTP::Status::forbidden, ContentTypes::TEXT_PLAIN, auth_error);
		}

		return std::nullopt;
	}

}
// namespace AqualinkAutomate::HTTP
