#include <source_location>

#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/responses/response_405.h"
#include "http/webroute_command_helpers.h"
#include "http/webroute_equipment_chemistry_controller.h"
#include "kernel/chemistry_controller_change.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{

	WebRoute_Equipment_ChemistryController::WebRoute_Equipment_ChemistryController(Kernel::HubLocator& hub_locator) :
		m_CommandDispatcher(hub_locator.TryFind<Interfaces::ICommandDispatcher>()),
		m_CommandTracker(hub_locator.TryFind<Kernel::CommandTracker>()),
		m_DataHub(hub_locator.TryFind<Kernel::DataHub>())
	{
	}

	HTTP::Response WebRoute_Equipment_ChemistryController::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Equipment_ChemistryController::OnRequest", std::source_location::current());

		switch (req.method())
		{
		case Verbs::get:
			return HandleGet(req);

		case Verbs::post:
			return HandlePost(req);

		default:
			return HTTP::Responses::Response_405(req);
		}
	}

	HTTP::Response WebRoute_Equipment_ChemistryController::HandleGet(const HTTP::Request& req) const
	{
		const bool has_settings = m_DataHub && m_DataHub->ChemistryController().has_value();

		const nlohmann::json body{
			{ "can_edit", m_CommandDispatcher && m_CommandDispatcher->CanChangeChemistryController() },
			{ "settings", has_settings ? nlohmann::json(m_DataHub->ChemistryController().value()) : nlohmann::json(nullptr) },
			{ "possible", Kernel::PossibleValuesToJson() }
		};
		return MakeJsonResponse(req, HTTP::Status::ok, body.dump());
	}

	HTTP::Response WebRoute_Equipment_ChemistryController::HandlePost(const HTTP::Request& req) const
	{
		if (auto response = RequireCommandDispatcher(req, m_CommandDispatcher); response.has_value())
		{
			return std::move(response.value());
		}

		const auto payload = nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false);
		const auto change = Kernel::ChemistryControllerChangeFromJson(payload);
		if (!change.has_value())
		{
			return MakeJsonResponse(req, HTTP::Status::bad_request, nlohmann::json{
				{ "error", "Each setting must be a known one, with a value that the panel accepts" },
				{ "code", "chemistry_invalid" }
			}.dump());
		}

		const auto result = m_CommandDispatcher->ChangeChemistryController(change.value());
		nlohmann::json body{ { "status", (Interfaces::ICommandDispatcher::CommandResult::Success == result) ? "success" : "error" } };
		NoteCommandId(body, result, m_CommandTracker);
		NoteBusyReason(body, result, "chemistry_busy", "The panel is still applying an earlier command; try again shortly");
		if (Interfaces::ICommandDispatcher::CommandResult::InvalidValue == result)
		{
			body["error"] = "Each target must be higher than its low alert and lower than its high alert";
			body["code"] = "chemistry_limits";
		}
		return MakeJsonResponse(req, StatusForCommandResult(result), body.dump());
	}

}
// namespace AqualinkAutomate::HTTP
