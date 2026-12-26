#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>

#include "http/server/make_response.h"
#include "http/server/responses/response_405.h"
#include "http/webroute_equipment_spalink.h"
#include "kernel/spa_link.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		std::string_view ActivityName(Kernel::SpaLink::Activities activity)
		{
			using enum Kernel::SpaLink::Activities;

			switch (activity)
			{
			case Reading: return "reading";
			case Writing: return "writing";
			case Done:    return "done";
			case Failed:  return "failed";
			case Idle:
			default:      return "idle";
			}
		}

		// The buttons of an "assign" request, or nullopt if one of them is incorrect.
		std::optional<std::map<std::uint8_t, std::string>> ReadButtons(const nlohmann::json& body)
		{
			const auto list = body.find("buttons");
			if ((body.end() == list) || !list->is_array() || list->empty())
			{
				return std::nullopt;
			}

			std::map<std::uint8_t, std::string> buttons;
			for (const auto& entry : *list)
			{
				if (!entry.is_object() || !entry.contains("button") || !entry["button"].is_number_unsigned() || !entry.contains("function") || !entry["function"].is_string())
				{
					return std::nullopt;
				}

				const auto number = entry["button"].get<std::uint64_t>();
				const auto function = entry["function"].get<std::string>();
				if ((number < 1) || (number > Kernel::SpaLink::BUTTON_COUNT) || function.empty() || !buttons.emplace(static_cast<std::uint8_t>(number), function).second)
				{
					return std::nullopt;
				}
			}
			return buttons;
		}
	}
	// unnamed namespace

	WebRoute_Equipment_SpaLink::WebRoute_Equipment_SpaLink(Kernel::HubLocator& hub_locator) :
		m_Controller(hub_locator.TryFind<Interfaces::ISpasideRemoteController>()),
		m_DataHub(hub_locator.TryFind<Kernel::DataHub>())
	{
	}

	HTTP::Response WebRoute_Equipment_SpaLink::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Equipment_SpaLink::OnRequest", std::source_location::current());

		switch (req.method())
		{
		case Verbs::get:
			return MakeJsonResponse(req, HTTP::Status::ok, BuildState().dump());

		case Verbs::post:
			return HandlePost(req);

		default:
			return HTTP::Responses::Response_405(req);
		}
	}

	nlohmann::json WebRoute_Equipment_SpaLink::BuildState() const
	{
		const auto spa_link = m_DataHub ? m_DataHub->SpaLink : Kernel::SpaLink{};

		auto buttons = nlohmann::json::array();
		for (std::uint8_t button = 1; button <= Kernel::SpaLink::BUTTON_COUNT; ++button)
		{
			const auto shown = spa_link.Buttons.find(button);
			const auto requested = spa_link.Requested.find(button);
			buttons.push_back({
				{ "button", button },
				{ "function", (spa_link.Buttons.end() == shown) ? nlohmann::json(nullptr) : nlohmann::json(shown->second) },
				{ "requested", (spa_link.Requested.end() == requested) ? nlohmann::json(nullptr) : nlohmann::json(requested->second) }
			});
		}

		return {
			{ "can_edit", m_Controller && m_Controller->CanEditSpaLink() },
			{ "status", ActivityName(spa_link.Activity) },
			{ "buttons", std::move(buttons) },
			{ "functions", spa_link.Functions }
		};
	}

	HTTP::Response WebRoute_Equipment_SpaLink::HandlePost(const HTTP::Request& req) const
	{
		const auto body = nlohmann::json::parse(req.body(), nullptr, false);
		if (body.is_discarded() || !body.is_object())
		{
			return MakeErrorResponse(req, HTTP::Status::bad_request, "invalid_json", "Invalid JSON in request body");
		}

		const auto action = body.contains("action") && body["action"].is_string() ? body["action"].get<std::string>() : std::string{};
		if (("read" != action) && ("assign" != action))
		{
			return MakeErrorResponse(req, HTTP::Status::bad_request, "spa_link_invalid_action", "'action' must be 'read' or 'assign'");
		}

		std::map<std::uint8_t, std::string> buttons;
		if ("assign" == action)
		{
			auto requested = ReadButtons(body);
			if (!requested.has_value())
			{
				return MakeErrorResponse(req, HTTP::Status::bad_request, "spa_link_invalid_buttons", "'buttons' must be a list with a 'button' (1 to 8) and a 'function' in each entry");
			}
			buttons = std::move(requested.value());
		}

		using enum Interfaces::ISpasideRemoteController::AssignResult;
		const auto result = !m_Controller ? NotAvailable : (buttons.empty() ? m_Controller->ReadSpaLink() : m_Controller->SetSpaLinkButtons(buttons));

		switch (result)
		{
		case Accepted:
			LogInfo(Channel::Web, std::format("Spa Link: the web interface asked to {}", buttons.empty() ? "read the buttons" : std::format("change {} button(s)", buttons.size())));
			return MakeJsonResponse(req, HTTP::Status::accepted, BuildState().dump());

		case InvalidRequest:
			return MakeErrorResponse(req, HTTP::Status::bad_request, "spa_link_unknown_function", "The panel does not offer one of the functions");

		case Busy:
			return MakeErrorResponse(req, HTTP::Status::conflict, "spaside_controller_busy", "A controller operation is in progress; retry shortly");

		case NotAvailable:
		default:
			return MakeErrorResponse(req, HTTP::Status::service_unavailable, "spa_link_not_available", "No emulated OneTouch can open the Spa Link menu now");
		}
	}

}
// namespace AqualinkAutomate::HTTP
