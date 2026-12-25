#include <algorithm>
#include <format>
#include <string>
#include <string_view>

#include <magic_enum/magic_enum.hpp>

#include "logging/logging.h"
#include "auxillaries/jandy_auxillary_id.h"
#include "auxillaries/jandy_auxillary_presence_override.h"
#include "auxillaries/jandy_auxillary_reconciliation.h"
#include "auxillaries/jandy_auxillary_span.h"
#include "auxillaries/jandy_auxillary_traits_types.h"
#include "devices/serial_adapter_device.h"
#include "factories/jandy_auxillary_factory.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/hub_events/data_hub_config_event_button_state_change.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "utility/panel_model.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{
	void SerialAdapterDevice::Command_SerialAdapter_Model(const uint16_t model_type) const
	{
		if (nullptr == JandyController::m_DataHub)
		{
			return;
		}

		// Shows which panel this is without a menu scrape. The screens of a OneTouch or iAqualink
		// give the same type and the part number of the CPU, so do not replace what they reported.
		auto& versions = JandyController::m_DataHub->EquipmentVersions;
		const auto type = Utility::PanelTypeFromModelNumber(model_type);

		if (type.has_value() && versions.Get("Type").empty())
		{
			versions.Set("Type", std::string{ type.value() });
		}

		if (versions.Get("Model").empty())
		{
			versions.Set("Model", type.has_value() ? std::format("{}", model_type) : std::format("0x{:04x}", model_type));
		}
	}

	void SerialAdapterDevice::Command_SerialAdapter_OpMode(const Messages::SerialAdapter_SCS_OpModes& op_mode) const
	{
		switch (op_mode)
		{
		case Messages::SerialAdapter_SCS_OpModes::Auto:
			JandyController::m_DataHub->Mode = Kernel::EquipmentMode::Normal;
			break;

		case Messages::SerialAdapter_SCS_OpModes::Service:
			JandyController::m_DataHub->Mode = Kernel::EquipmentMode::Service;
			break;

		case Messages::SerialAdapter_SCS_OpModes::Timeout:
			JandyController::m_DataHub->Mode = Kernel::EquipmentMode::TimeOut;
			break; 

		case Messages::SerialAdapter_SCS_OpModes::Unknown:
		default:
			break;
		}
	}

	void SerialAdapterDevice::Command_SerialAdapter_Options([[maybe_unused]] const Messages::SerialAdapter_SCS_Options& options) const
	{
		// Intentionally empty: the reported system options are not yet consumed by the DataHub.
	}

	void SerialAdapterDevice::Command_SerialAdapter_BatteryCondition([[maybe_unused]] const Messages::SerialAdapter_SCS_BatteryCondition& battery_condition) const
	{
		// Intentionally empty: the reported battery condition is not yet consumed by the DataHub.
	}

	void SerialAdapterDevice::Command_SerialAdapter_AirTemperature(const Kernel::Temperature& temperature) const
	{
		if (SERIALADAPTER_INVALID_TEMPERATURE_CUTOFF < temperature.InCelsius().value())
		{
			JandyController::m_DataHub->AirTemp(temperature);
		}
	}

	void SerialAdapterDevice::Command_SerialAdapter_PoolTemperature(const Kernel::Temperature& temperature) const
	{
		if (SERIALADAPTER_INVALID_TEMPERATURE_CUTOFF < temperature.InCelsius().value())
		{
			JandyController::m_DataHub->PoolTemp(temperature);
		}
	}

	void SerialAdapterDevice::Command_SerialAdapter_SpaTemperature(const Kernel::Temperature& temperature) const
	{
		if (SERIALADAPTER_INVALID_TEMPERATURE_CUTOFF < temperature.InCelsius().value())
		{
			JandyController::m_DataHub->SpaTemp(temperature);
		}
	}

	void SerialAdapterDevice::Command_SerialAdapter_SolarTemperature([[maybe_unused]] const Kernel::Temperature& temperature) const
	{
		// Intentionally empty: solar temperature is reported by the adapter but not yet
		// surfaced to the DataHub.
	}

	bool SerialAdapterDevice::IsSolarHeatReportedAsExtraAux()
	{
		using namespace Kernel::AuxillaryTraitsTypes;

		// Only an enabled solar heater is proof that the panel has one: the iAqualink status also
		// lists solar heat as "off", and it is not known if it does so on a panel without it.
		if (!m_SolarHeatConfirmed)
		{
			m_SolarHeatConfirmed = std::ranges::any_of(JandyController::m_DataHub->DevicesOfType(AuxillaryTypes::Heater), [](const auto& heater)
			{
				const auto status = heater->AuxillaryTraits.TryGet(HeaterStatusTrait{});
				return ("Solar Heat" == heater->AuxillaryTraits.TryGet(LabelTrait{}).value_or(std::string{}))
					&& ((Kernel::HeaterStatuses::Enabled == status) || (Kernel::HeaterStatuses::Heating == status));
			});
		}

		return m_SolarHeatConfirmed;
	}

	void SerialAdapterDevice::Command_SerialAdapter_AuxillaryStatus(const Auxillaries::JandyAuxillaryIds& aux_id, const Auxillaries::JandyAuxillaryStatuses& status)
	{
		std::shared_ptr<Kernel::AuxillaryDevice> aux_ptr(nullptr);

		//
		// A reply about an aux the detected panel model cannot have is not evidence that the
		// relay exists -- it is the answer to a question we should not have asked. Creating a
		// device from one is what produced generically-labelled phantoms ("Aux B1", "Extra
		// Aux") on panels with a single power centre. Drop it: neither create nor update.
		//

		if (nullptr == JandyController::m_DataHub)
		{
			return;
		}

		if (const auto span = Auxillaries::AuxillaryModelSpan::FromDataHub(*JandyController::m_DataHub); !span.Contains(aux_id))
		{
			LogDebug(Channel::Devices, std::format("Ignoring auxillary status for {}; the detected panel model has no such relay", magic_enum::enum_name(aux_id)));
			return;
		}

		// An operator-forced Absent override must survive the next wire reply, not just the
		// moment it was applied, otherwise it flip-flops back the next time the panel answers.
		if (nullptr != JandyController::m_PreferencesHub && Auxillaries::IsForcedAbsent(aux_id, JandyController::m_PreferencesHub->AuxPresenceOverrides))
		{
			LogDebug(Channel::Devices, std::format("Ignoring auxillary status for {}; forced absent by operator override", magic_enum::enum_name(aux_id)));
			return;
		}

		// The panel has either solar heat or an Extra Aux relay, and reports both with the same
		// device id. With solar heat, the value is the solar setting, which the Solar Heat entry
		// already shows. An entry that the operator named or forced present stays.
		if (Auxillaries::JandyAuxillaryIds::ExtraAux == aux_id)
		{
			const bool is_forced_present = (nullptr != JandyController::m_PreferencesHub) && Auxillaries::IsForcedPresent(aux_id, JandyController::m_PreferencesHub->AuxPresenceOverrides);
			const auto extra_aux = JandyController::m_DataHub->Devices.FindById(Auxillaries::AuxStableId(aux_id));
			const auto label = (nullptr != extra_aux) ? extra_aux->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{}) : std::nullopt;
			const bool is_named = label.has_value() && !Auxillaries::ParseAuxId(std::string_view{ label.value() }).has_value();

			if (!is_forced_present && !is_named && IsSolarHeatReportedAsExtraAux())
			{
				if (nullptr != extra_aux)
				{
					LogInfo(Channel::Devices, "Removing the Extra Aux entry; on this panel the value is the solar heat setting");
					JandyController::m_DataHub->Devices.Remove(extra_aux);
				}
				return;
			}
		}

		//
		// Find (or create) a device that matches this auxillary, reconciling by the stable id
		// derived from the aux id (matches a cache-restored placeholder regardless of label).
		//

		if (auto existing = JandyController::m_DataHub->Devices.FindById(Auxillaries::AuxStableId(aux_id)); nullptr != existing)
		{
			aux_ptr = existing;
			// Grant the aux identity to a cache-restored placeholder (which lacks it).
			Auxillaries::EnsureAuxIdentity(aux_ptr, aux_id);
		}
		else if (auto new_aux_ptr = Factory::JandyAuxillaryFactory::Instance().SerialAdapterDevice_CreateDevice(aux_id, status); new_aux_ptr.has_value())
		{
			JandyController::m_DataHub->Devices.Add(new_aux_ptr.value());
			aux_ptr = new_aux_ptr.value();
		}
		else
		{
			LogDebug(Channel::Devices, std::format("Failed to create auxillary device; error reported was: {}", new_aux_ptr.error().message()));
		}

		//
		// Update the auxillary's status
		//

		if (nullptr != aux_ptr)
		{
			switch (status)
			{
			case Auxillaries::JandyAuxillaryStatuses::Off:
				aux_ptr->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::Off);
				break;

			case Auxillaries::JandyAuxillaryStatuses::On:
				aux_ptr->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::On);
				break;

			case Auxillaries::JandyAuxillaryStatuses::Unknown:
				[[fallthrough]];
			default:
				aux_ptr->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::Unknown);
				break;
			}

			// This is real wire evidence -- clear any "synthesized by a forced-present operator
			// override, not yet independently confirmed" marker so the slot now reads as detected.
			aux_ptr->AuxillaryTraits.Set(Auxillaries::SynthesizedTrait{}, false);

			// Collapse any legacy random-id cache placeholder for this aux onto the live device at
			// the first touch, so it never reaches the MQTT/HA publishers as a duplicate.
			Auxillaries::RemoveOrphanAuxPlaceholders(JandyController::m_DataHub->Devices, aux_id, aux_ptr);

			// Signal that a button state change has occurred.
			auto status_string = Kernel::AuxillaryTraitsTypes::ConvertStatusToString(aux_ptr);
			std::string label;
			if (auto label_opt = aux_ptr->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{}); label_opt.has_value())
			{
				label = label_opt.value();
			}
			JandyController::m_DataHub->EmitButtonStateChange(aux_ptr->Id(), status_string, label);
		}
	}

}
// namespace AqualinkAutomate::Devices
