#include <algorithm>
#include <format>

#include <boost/uuid/string_generator.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <magic_enum/magic_enum.hpp>

#include "http/webroute_equipment_buttons.h"
#include "http/json/json_equipment.h"
#include "http/server/parse_query_string.h"
#include "http/server/server_fields.h"
#include "http/server/responses/response_405.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/heater_report.h"
#include "kernel/auxillary_devices/light_description.h"
#include "kernel/auxillary_devices/pump_readings.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace
{

	template<typename DeviceType>
	nlohmann::json BuildButtonJson(const DeviceType& device, const nlohmann::json& label_overrides, bool show_aux_id, const AqualinkAutomate::Interfaces::ICommandDispatcher* dispatcher)
	{
		using namespace AqualinkAutomate;

		nlohmann::json button;

		button["id"] = boost::uuids::to_string(device->Id());

		// The protocol-native short id ("Aux5"), if known - lets the UI show
		// "friendly name (aux id)" and resolve a device by its hardware label.
		std::string hardware_id;
		if (device->AuxillaryTraits.Has(Kernel::AuxillaryTraitsTypes::HardwareLabelTrait{}))
		{
			hardware_id = *(device->AuxillaryTraits[Kernel::AuxillaryTraitsTypes::HardwareLabelTrait{}]);
			button["hardware_id"] = hardware_id;
		}

		if (device->AuxillaryTraits.Has(Kernel::AuxillaryTraitsTypes::LabelTrait{}))
		{
			const std::string label = *(device->AuxillaryTraits[Kernel::AuxillaryTraitsTypes::LabelTrait{}]);
			button["label"] = label;

			// display_label = override (else canonical label), optionally + " (Aux5)".
			button["display_label"] = HTTP::JSON::ComputeDisplayLabel(label, hardware_id, label_overrides, show_aux_id);
		}

		if (Kernel::AuxillaryTraitsTypes::HasStatus(device))
		{
			button["status"] = Kernel::AuxillaryTraitsTypes::ConvertStatusToString(device);
		}

		// controllable = the device is operated by an on/off toggle. The
		// chlorinator (a % setpoint, surfaced in the chemistry view) and
		// Unknown-type devices are configurable/informational, not toggles.
		//
		// A Light is a separate RS-485 colour-light controller (bus ids 0xF0-0xF4) that only
		// reports state; an aux relay switches it. It is controllable only when it is linked to
		// that relay (--jandy-light-aux-map). Without the link no controller can act on it, and
		// a toggle would always return 422.
		bool controllable = false;
		if (device->AuxillaryTraits.Has(Kernel::AuxillaryTraitsTypes::AuxillaryTypeTrait{}))
		{
			const auto device_type = *(device->AuxillaryTraits[Kernel::AuxillaryTraitsTypes::AuxillaryTypeTrait{}]);
			button["device_type"] = std::string(magic_enum::enum_name(device_type));
			controllable = (device_type != Kernel::AuxillaryTraitsTypes::AuxillaryTypes::Chlorinator
				&& (device_type != Kernel::AuxillaryTraitsTypes::AuxillaryTypes::Light
					|| device->AuxillaryTraits.Has(Kernel::AuxillaryTraitsTypes::DrivingRelayTrait{}))
				&& device_type != Kernel::AuxillaryTraitsTypes::AuxillaryTypes::Unknown);
		}
		button["controllable"] = controllable;

		if (const auto pump_type = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::PumpTypeTrait{}); pump_type.has_value())
		{
			button["pump_type"] = std::string{ magic_enum::enum_name(pump_type.value()) };
		}
		if (const auto body = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::BodyOfWaterTrait{}); body.has_value())
		{
			button["body_of_water"] = std::string{ magic_enum::enum_name(body.value()) };
		}

		Kernel::WritePumpReadings(button, *device);
		Kernel::WriteHeaterReports(button, *device);
		if (const auto light = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LightDescriptionTrait{}); light.has_value())
		{
			Kernel::WriteLightDescription(button, light.value());
			button["light_settable"] = (nullptr != dispatcher) && dispatcher->CanSetLight(light.value());
		}

		return button;
	}

}
// anonymous namespace

namespace AqualinkAutomate::HTTP
{

	WebRoute_Equipment_Buttons::WebRoute_Equipment_Buttons(Kernel::HubLocator& hub_locator) :
		Interfaces::IWebRoute<EQUIPMENTBUTTONS_ROUTE_URL>(),
		m_DataHub(hub_locator.Find<Kernel::DataHub>()),
		m_PreferencesHub(hub_locator.Find<Kernel::PreferencesHub>()),
		m_CommandDispatcher(hub_locator.TryFind<Interfaces::ICommandDispatcher>())
    {
    }

    HTTP::Response WebRoute_Equipment_Buttons::OnRequest(const HTTP::Request& req)
    {
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_EquipmentButtons::OnRequest", std::source_location::current());

		switch (req.method())
		{
		case HTTP::Verbs::get:
			return ButtonCollection_GetHandler(req);

		case HTTP::Verbs::post:
			return ButtonCollection_PostHandler(req);

		default:
			return HTTP::Responses::Response_405(req);
		}
    }

	HTTP::Response WebRoute_Equipment_Buttons::ButtonCollection_GetHandler(const HTTP::Request& req)
	{
		nlohmann::json buttons;
		nlohmann::json all_buttons;

		// User-friendly display names keyed by canonical label (empty if none).
		const nlohmann::json label_overrides = m_PreferencesHub ? m_PreferencesHub->LabelOverrides : nlohmann::json::object();
		const bool show_aux_id = m_PreferencesHub && m_PreferencesHub->ShowAuxIdInLabel;

		const auto all_devices = m_DataHub->Devices.FindByTrait(Kernel::AuxillaryTraitsTypes::AuxillaryTypeTrait{});
		std::ranges::for_each(all_devices, [&buttons, &label_overrides, show_aux_id, this](const auto& device)
			{
				buttons.push_back(BuildButtonJson(device, label_overrides, show_aux_id, m_CommandDispatcher.get()));
			}
		);

		all_buttons["buttons"] = buttons;

        HTTP::Response resp{HTTP::Status::ok, req.version()};

        resp.set(boost::beast::http::field::server, ServerFields::Server());
		resp.set(boost::beast::http::field::content_type, ContentTypes::APPLICATION_JSON);
        resp.keep_alive(req.keep_alive());
        resp.body() = all_buttons.dump();
        resp.prepare_payload();

        return resp;
	}

	HTTP::Response WebRoute_Equipment_Buttons::ButtonCollection_PostHandler(const HTTP::Request& req) const
    {
        HTTP::Response resp{HTTP::Status::ok, req.version()};

        resp.set(boost::beast::http::field::server, ServerFields::Server());
		resp.set(boost::beast::http::field::content_type, ContentTypes::TEXT_HTML);
        resp.keep_alive(req.keep_alive());
        resp.body() = std::string("");
        resp.prepare_payload();

        return resp;
	}

}
// namespace AqualinkAutomate::HTTP
