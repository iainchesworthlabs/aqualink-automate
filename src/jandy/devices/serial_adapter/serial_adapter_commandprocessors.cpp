#include <algorithm>
#include <format>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>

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
#include "profiling/factories/profiling_unit_factory.h"
#include "startup/jandy_panel_features.h"
#include "utility/panel_model.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{
	namespace
	{
		std::optional<bool> IsOn(Auxillaries::JandyAuxillaryStatuses status)
		{
			switch (status)
			{
			case Auxillaries::JandyAuxillaryStatuses::On:
				return true;

			case Auxillaries::JandyAuxillaryStatuses::Off:
				return false;

			case Auxillaries::JandyAuxillaryStatuses::Unknown:
			default:
				return std::nullopt;
			}
		}
	}
	// anonymous namespace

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

	void SerialAdapterDevice::Command_SerialAdapter_OpMode(const Messages::SerialAdapter_SCS_OpModes& op_mode)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SerialAdapterDevice::Command_SerialAdapter_OpMode", std::source_location::current());

		using enum Messages::SerialAdapter_SCS_OpModes;

		const auto previous = std::exchange(m_ReportedOpMode, op_mode);
		if (previous != op_mode)
		{
			LogInfo(Channel::Devices, std::format("Serial Adapter ({}): the panel reports the operating mode {}", DeviceId(), magic_enum::enum_name(op_mode)));
		}

		switch (op_mode)
		{
		case Auto:
			// The screen of a OneTouch can also show service mode. "Auto" ends it only if this panel
			// reported service mode or timeout mode before. If not, the two sources do not agree, and
			// the app must not send commands while somebody works on the equipment.
			if ((Service == previous) || (Timeout == previous))
			{
				JandyController::m_DataHub->Mode(Kernel::EquipmentMode::Normal);
			}
			break;

		case Service:
			JandyController::m_DataHub->Mode(Kernel::EquipmentMode::Service);
			break;

		case Timeout:
			JandyController::m_DataHub->Mode(Kernel::EquipmentMode::TimeOut);
			break; 

		case Unknown:
		default:
			break;
		}
	}

	void SerialAdapterDevice::Command_SerialAdapter_Options(const Messages::SerialAdapter_SCS_Options& options) const
	{
		// The factory calibration switch (S1 #5) also removes the cooldown.
		JandyController::m_DataHub->IsHeaterCooldownDisabled = options.HeaterCoolDownDisabled || options.ServiceCalibrationMode;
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

	std::optional<uint8_t> SerialAdapterDevice::LightFor(Auxillaries::JandyAuxillaryIds aux_id) const
	{
		const auto& data_hub = *JandyController::m_DataHub;
		const auto span = Auxillaries::AuxillaryModelSpan::FromDataHub(data_hub);
		return SerialAdapter::LightForAuxillary(aux_id, span.IsKnown() ? static_cast<uint8_t>(data_hub.ExpectedAuxillaryCount) : uint8_t{ 0 });
	}

	bool SerialAdapterDevice::IsShownByLight(Auxillaries::JandyAuxillaryIds aux_id) const
	{
		const auto check = m_LightChecks.find(aux_id);
		return (m_LightChecks.end() != check)
			&& check->second.is_trusted
			&& (LightFor(aux_id) == check->second.light)
			&& (nullptr != JandyController::m_DataHub->Devices.FindById(Auxillaries::AuxStableId(aux_id)));
	}

	void SerialAdapterDevice::NoteAuxillaryReply(Auxillaries::JandyAuxillaryIds aux_id, Auxillaries::JandyAuxillaryStatuses status)
	{
		const auto is_on = IsOn(status);
		if ((nullptr == JandyController::m_DataHub) || !is_on.has_value())
		{
			return;
		}

		const auto light = LightFor(aux_id);
		if (!light.has_value())
		{
			return;
		}

		auto& check = m_LightChecks[aux_id];
		if (light.value() != check.light)
		{
			// The panel size is now known, and the relay has a different light.
			check = LightCheck{ .light = light.value() };
		}
		check.reply = is_on;
	}

	void SerialAdapterDevice::ApplyLights(std::span<const uint8_t> data)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SerialAdapterDevice::ApplyLights", std::source_location::current());

		using SerialAdapter::LightPicture;

		if (nullptr == JandyController::m_DataHub)
		{
			return;
		}

		const auto& data_hub = *JandyController::m_DataHub;
		if (!Jandy::Startup::IsFeatureUsable(Jandy::Startup::PanelFeature::SerialAdapterLights, data_hub.EquipmentVersions.FirmwareRevision()))
		{
			return;
		}

		const auto picture = LightPicture::Decode(data);
		if (!picture.has_value())
		{
			return;
		}

		ApplyAuxillaryLights(picture.value());

		if (data_hub.HasSeparateEquipment())
		{
			// These are the lights of the two pumps, and the other controllers report the pumps. A light
			// flashes while the panel keeps a pump on after heating. It also flashes while the panel
			// holds both pumps for the valves of a shared heater: a heater is then enabled, but not on.
			const bool is_heater_waiting = (SerialAdapter::LightState::Off != picture->At(LightPicture::POOL_HEATER_ENABLED))
				|| (SerialAdapter::LightState::Off != picture->At(LightPicture::SPA_HEATER_ENABLED));
			const auto is_flashing = [&picture](std::uint8_t light) { return SerialAdapter::LightState::Flashing == picture->At(light); };
			JandyController::m_DataHub->BodyPumpKeptOn(Kernel::BodyOfWaterIds::Pool, !is_heater_waiting && is_flashing(LightPicture::FILTER_PUMP));
			if (!is_heater_waiting)
			{
				JandyController::m_DataHub->BodyPumpKeptOn(Kernel::BodyOfWaterIds::Spa, is_flashing(LightPicture::SPA));
			}
		}
		else
		{
			ApplyFilterPumpLight(picture->At(LightPicture::FILTER_PUMP));
			ApplySpaLight(picture->At(LightPicture::SPA));
		}

		ApplyHeaterLights("Pool Heat", picture->At(LightPicture::POOL_HEATER_HEATING), picture->At(LightPicture::POOL_HEATER_ENABLED));
		ApplyHeaterLights("Spa Heat", picture->At(LightPicture::SPA_HEATER_HEATING), picture->At(LightPicture::SPA_HEATER_ENABLED));
		ApplyHeaterLights("Solar Heat", picture->At(LightPicture::SOLAR_HEATING), picture->At(LightPicture::SOLAR_ENABLED));
	}

	void SerialAdapterDevice::ApplyAuxillaryLights(const SerialAdapter::LightPicture& picture)
	{
		for (auto& [aux_id, check] : m_LightChecks)
		{
			const auto light = picture.At(check.light);
			if (SerialAdapter::LightState::Flashing == light)
			{
				continue;
			}

			const bool is_on = (SerialAdapter::LightState::On == light);
			if (const auto reply = std::exchange(check.reply, std::nullopt); reply.has_value())
			{
				if (reply.value() == is_on)
				{
					// Two disagreements in sequence are proof of a wrong light, and that stays.
					check.disagreements = (check.disagreements < LIGHT_DISAGREEMENT_LIMIT) ? uint8_t{ 0 } : check.disagreements;
				}
				else if ((check.disagreements < LIGHT_DISAGREEMENT_LIMIT) && (LIGHT_DISAGREEMENT_LIMIT == ++check.disagreements))
				{
					LogWarning(Channel::Devices, std::format("Light {} does not show the state of {} on this panel; the app asks the panel for the state", check.light, magic_enum::enum_name(aux_id)));
				}
				check.is_trusted = (0 == check.disagreements);
			}

			if (!IsShownByLight(aux_id))
			{
				continue;
			}

			const auto device = JandyController::m_DataHub->Devices.FindById(Auxillaries::AuxStableId(aux_id));
			const auto status = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::AuxillaryStatusTrait{});
			if (status != (is_on ? Kernel::AuxillaryStatuses::On : Kernel::AuxillaryStatuses::Off))
			{
				Command_SerialAdapter_AuxillaryStatus(aux_id, is_on ? Auxillaries::JandyAuxillaryStatuses::On : Auxillaries::JandyAuxillaryStatuses::Off);
			}
		}
	}

	void SerialAdapterDevice::ApplyFilterPumpLight(SerialAdapter::LightState light)
	{
		// A light that starts to flash while the pump is on: the panel turns the pump off after a delay.
		if (SerialAdapter::LightState::Flashing == light)
		{
			m_IsFilterPumpLightFlashing = true;
			JandyController::m_DataHub->BeginHeaterCooldown(Kernel::DataHub::CooldownReason::FilterPumpOff);
		}
		else if (std::exchange(m_IsFilterPumpLightFlashing, false))
		{
			JandyController::m_DataHub->EndHeaterCooldown();
		}

		// Other devices also report the pump, spa and heaters, so act only when the light changes.
		if ((SerialAdapter::LightState::Flashing == light) || (m_AppliedFilterPumpLight == light))
		{
			return;
		}

		auto pumps = JandyController::m_DataHub->FilterPumps();
		if (pumps.empty())
		{
			return;
		}
		m_AppliedFilterPumpLight = light;

		const auto status = (SerialAdapter::LightState::On == light) ? Kernel::PumpStatuses::Running : Kernel::PumpStatuses::Off;
		for (const auto& pump : pumps)
		{
			if (status == pump->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::PumpStatusTrait{}))
			{
				continue;
			}

			pump->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::PumpStatusTrait{}, status);
			JandyController::m_DataHub->EmitButtonStateChange(pump->Id(), Kernel::AuxillaryTraitsTypes::ConvertStatusToString(pump), pump->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{}).value_or(std::string{}));
		}
	}

	void SerialAdapterDevice::ApplySpaLight(SerialAdapter::LightState light)
	{
		if ((SerialAdapter::LightState::Flashing == light) || (m_AppliedSpaLight == light))
		{
			return;
		}
		if (Kernel::PoolConfigurations::DualBody_SharedEquipment != JandyController::m_DataHub->PoolConfiguration)
		{
			return;
		}
		m_AppliedSpaLight = light;

		// A light that is off does not show which of the other modes the panel uses.
		const auto mode = JandyController::m_DataHub->CirculationMode;
		if ((SerialAdapter::LightState::On == light) && (Kernel::CirculationModes::Spa != mode))
		{
			JandyController::m_DataHub->SetCirculationMode(Kernel::CirculationModes::Spa);
		}
		else if ((SerialAdapter::LightState::Off == light) && (Kernel::CirculationModes::Spa == mode))
		{
			JandyController::m_DataHub->SetCirculationMode(Kernel::CirculationModes::Pool);
		}
	}

	void SerialAdapterDevice::ApplyHeaterLights(const std::string& label, SerialAdapter::LightState heating, SerialAdapter::LightState enabled)
	{
		using SerialAdapter::LightState;

		if ((LightState::Flashing == heating) || (LightState::Flashing == enabled))
		{
			return;
		}

		auto status = Kernel::HeaterStatuses::Off;
		if (LightState::On == heating)
		{
			status = Kernel::HeaterStatuses::Heating;
		}
		else if (LightState::On == enabled)
		{
			status = Kernel::HeaterStatuses::Enabled;
		}

		if (const auto applied = m_AppliedHeaterLights.find(label); (m_AppliedHeaterLights.end() != applied) && (status == applied->second))
		{
			return;
		}

		const auto heaters = JandyController::m_DataHub->Devices.FindByLabel(label);
		if (heaters.empty())
		{
			return;
		}
		m_AppliedHeaterLights[label] = status;

		const auto& heater = heaters.front();
		if (status == heater->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::HeaterStatusTrait{}))
		{
			return;
		}

		heater->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::HeaterStatusTrait{}, status);
		JandyController::m_DataHub->EmitButtonStateChange(heater->Id(), Kernel::AuxillaryTraitsTypes::ConvertStatusToString(heater), label);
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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SerialAdapterDevice::Command_SerialAdapter_AuxillaryStatus", std::source_location::current());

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
			LogDebug(Channel::Devices, [&] { return std::format("Ignoring auxillary status for {}; the detected panel model has no such relay", magic_enum::enum_name(aux_id)); });
			return;
		}

		// An operator-forced Absent override must survive the next wire reply, not just the
		// moment it was applied, otherwise it flip-flops back the next time the panel answers.
		if (nullptr != JandyController::m_PreferencesHub && Auxillaries::IsForcedAbsent(aux_id, JandyController::m_PreferencesHub->AuxPresenceOverrides))
		{
			LogDebug(Channel::Devices, [&] { return std::format("Ignoring auxillary status for {}; forced absent by operator override", magic_enum::enum_name(aux_id)); });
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
			LogDebug(Channel::Devices, [&] { return std::format("Failed to create auxillary device; error reported was: {}", new_aux_ptr.error().message()); });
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
