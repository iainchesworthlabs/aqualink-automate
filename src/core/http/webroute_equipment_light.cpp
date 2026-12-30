#include <cstdint>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <string>

#include <boost/url/parse.hpp>
#include <boost/uuid/string_generator.hpp>
#include <boost/uuid/uuid.hpp>
#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/server_fields.h"
#include "http/server/server_types.h"
#include "http/webroute_command_helpers.h"
#include "http/webroute_equipment_light.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{
	namespace
	{
		using CommandResult = Interfaces::ICommandDispatcher::CommandResult;

		// The last segment of the path.
		std::optional<boost::uuids::uuid> ParseLightId(const HTTP::Request& req)
		{
			const auto url = boost::urls::parse_origin_form(req.target());
			if (!url.has_value() || url->segments().empty())
			{
				return std::nullopt;
			}

			try
			{
				return boost::uuids::string_generator()(std::string{ url->segments().back() });
			}
			catch (const std::runtime_error&)
			{
				return std::nullopt;
			}
		}
	}
	// unnamed namespace

	WebRoute_Equipment_Light::WebRoute_Equipment_Light(Kernel::HubLocator& hub_locator) :
		m_CommandDispatcher(hub_locator.TryFind<Interfaces::ICommandDispatcher>()),
		m_CommandTracker(hub_locator.TryFind<Kernel::CommandTracker>())
	{
	}

	HTTP::Response WebRoute_Equipment_Light::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Equipment_Light::OnRequest", std::source_location::current());

		return HandleJsonCommandRoute(req, m_CommandDispatcher, [&req, this](const nlohmann::json& payload)
		{
			return HandleLightCommand(req, payload);
		});
	}

	HTTP::Response WebRoute_Equipment_Light::HandleLightCommand(const HTTP::Request& req, const nlohmann::json& payload) const
	{
		constexpr std::int64_t MAXIMUM_PERCENT{ 100 };

		const auto light_id = ParseLightId(req);
		if (!light_id.has_value())
		{
			return MakeResponse(req, HTTP::Status::not_found, ContentTypes::TEXT_PLAIN, "unknown light");
		}

		const auto level = payload.find("brightness_percent");
		const auto pattern = payload.find("light_pattern");
		if ((payload.end() == level) == (payload.end() == pattern))
		{
			return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "send one of 'brightness_percent' and 'light_pattern'");
		}

		nlohmann::json body;
		auto result = CommandResult::InvalidValue;
		if (payload.end() != level)
		{
			if (!level->is_number_integer() || (0 > level->get<std::int64_t>()) || (MAXIMUM_PERCENT < level->get<std::int64_t>()))
			{
				return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "'brightness_percent' must be a whole number from 0 to 100");
			}
			body["brightness_percent"] = *level;
			result = m_CommandDispatcher->SetLightLevel(light_id.value(), static_cast<std::uint8_t>(level->get<std::int64_t>()));
		}
		else
		{
			if (!pattern->is_string())
			{
				return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "'light_pattern' must be a string");
			}
			body["light_pattern"] = *pattern;
			result = m_CommandDispatcher->SetLightPattern(light_id.value(), pattern->get<std::string>());
		}

		switch (result)
		{
		case CommandResult::DeviceNotFound:
			return MakeResponse(req, HTTP::Status::not_found, ContentTypes::TEXT_PLAIN, "unknown light");
		case CommandResult::InvalidValue:
			return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "the light does not have this value");
		case CommandResult::UnknownEquipmentType:
			return MakeResponse(req, HTTP::Status::unprocessable_entity, ContentTypes::TEXT_PLAIN, "the device does not have this control");
		default:
			break;
		}

		body["status"] = (CommandResult::Success == result) ? "success" : "error";
		NoteCommandId(body, result, m_CommandTracker);
		NoteBusyReason(body, result, "light_busy", "A previous command is still being applied; try again shortly");
		return MakeJsonResponse(req, StatusForCommandResult(result), body.dump());
	}

}
// namespace AqualinkAutomate::HTTP
