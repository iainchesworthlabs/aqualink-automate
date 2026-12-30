#include <algorithm>
#include <format>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <magic_enum/magic_enum.hpp>

#include "auxillaries/jandy_auxillary_traits_types.h"
#include "devices/spaside_remote_controller.h"
#include "devices/spaside_remote_device.h"
#include "devices/capabilities/spa_switch_configurator.h"
#include "interfaces/idevice.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "logging/logging.h"
#include "utility/case_insensitive_comparision.h"
#include "utility/string_manipulation.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{

	namespace
	{

		// Appends a RemoteState for a device IF it is a SpasideRemoteDevice (otherwise no-op). Extracted
		// verbatim from the ForEachDevice lambda in Remotes() to keep that lambda within the line budget.
		void AppendSpasideRemoteState(const Interfaces::IDevice& device, std::vector<Interfaces::ISpasideRemoteController::RemoteState>& remotes)
		{
			const auto* spaside = dynamic_cast<const SpasideRemoteDevice*>(&device);
			if (nullptr == spaside)
			{
				return;
			}

			Interfaces::ISpasideRemoteController::RemoteState state;
			state.address = spaside->DeviceId().Id()();
			state.device_class = std::string(magic_enum::enum_name(spaside->DeviceId().Class()));
			state.emulated = spaside->IsEmulated();
			state.button_count = spaside->ButtonCount();
			state.poll_count = spaside->PollCount();
			state.last_button = spaside->LastButton();
			state.led_image_seen = spaside->LedImageSeen();
			state.leds = spaside->LedStates();
			state.led_image = spaside->LedImageHex();

			// The device owns the protocol knowledge of how each physical key maps to a config
			// switch:button (the web layer must not encode it). Copy it into the plain interface type.
			for (const auto& button : spaside->ButtonLayout())
			{
				Interfaces::ISpasideRemoteController::Button b;
				b.index = button.index;
				b.switch_number = button.switch_number;
				b.button_number = button.button_number;
				b.assignable = button.assignable;
				state.buttons.push_back(b);
			}

			remotes.push_back(std::move(state));
		}

		Interfaces::ISpasideRemoteController::AssignResult ToAssignResult(Capabilities::ActuationResult result)
		{
			using AssignResult = Interfaces::ISpasideRemoteController::AssignResult;

			switch (result)
			{
			case Capabilities::ActuationResult::Accepted:      return AssignResult::Accepted;
			case Capabilities::ActuationResult::Busy:          return AssignResult::Busy;
			case Capabilities::ActuationResult::InvalidValue:
			case Capabilities::ActuationResult::MappingFailed: return AssignResult::InvalidRequest;
			default:                                           return AssignResult::NotAvailable;
			}
		}

	}
	// anonymous namespace

	SpasideRemoteController::SpasideRemoteController(std::shared_ptr<Kernel::EquipmentHub> equipment_hub, std::shared_ptr<Kernel::DataHub> data_hub) :
		m_EquipmentHub(std::move(equipment_hub)),
		m_DataHub(std::move(data_hub))
	{
	}

	std::vector<Interfaces::ISpasideRemoteController::RemoteState> SpasideRemoteController::Remotes() const
	{
		std::vector<RemoteState> remotes;

		if (nullptr == m_EquipmentHub)
		{
			return remotes;
		}

		m_EquipmentHub->ForEachDevice([&remotes](Interfaces::IDevice& device)
		{
			AppendSpasideRemoteState(device, remotes);
		});

		return remotes;
	}

	Interfaces::ISpasideRemoteController::PressResult SpasideRemoteController::PressButton(uint8_t address, uint8_t button_index)
	{
		if (nullptr == m_EquipmentHub)
		{
			return PressResult::RemoteNotFound;
		}

		SpasideRemoteDevice* target{ nullptr };
		m_EquipmentHub->ForEachDevice([&target, address](Interfaces::IDevice& device)
		{
			auto* spaside = dynamic_cast<SpasideRemoteDevice*>(&device);
			if ((nullptr != spaside) && (spaside->DeviceId().Id()() == address))
			{
				target = spaside;
			}
		});

		if (nullptr == target)
		{
			return PressResult::RemoteNotFound;
		}

		// Only an emulated remote can be actuated: for a passively-observed real remote WE are not
		// the transmitter (the press would be silently dropped by Capabilities::Emulated), so reject
		// it explicitly rather than pretend it worked.
		if (!target->IsEmulationActive())
		{
			return PressResult::NotEmulated;
		}

		// Buttons are 1..button_count (0 is the idle/release code, not a press).
		if ((button_index < 1) || (button_index > target->ButtonCount()))
		{
			return PressResult::InvalidButton;
		}

		LogInfo(Channel::Web, std::format("SpasideRemoteController: injecting press of button {} on emulated remote 0x{:02x}", button_index, address));
		target->PressButton(button_index);
		return PressResult::Success;
	}

	bool SpasideRemoteController::IsNameOfSeveralAuxillaries(const std::string& name) const
	{
		if (nullptr == m_DataHub)
		{
			return false;
		}

		// Count the auxiliaries and not the devices: an auxiliary can have two devices for a short time.
		std::set<Auxillaries::JandyAuxillaryIds> ids;
		for (const auto& device : m_DataHub->Devices.FindByTrait(Auxillaries::JandyAuxillaryId{}))
		{
			const auto id = device->AuxillaryTraits.TryGet(Auxillaries::JandyAuxillaryId{});
			const auto label = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{});
			if (id.has_value() && label.has_value() && Utility::EqualsCaseInsensitive(Utility::TrimWhitespace(label.value()), Utility::TrimWhitespace(name)))
			{
				ids.insert(id.value());
			}
		}
		return ids.size() > 1;
	}

	Interfaces::ISpasideRemoteController::AssignResult SpasideRemoteController::SetButtonAssignment(uint8_t switch_number, uint8_t button_number, const std::string& function)
	{
		// Programming is a CONTROLLER-config operation keyed by the controller's own switch
		// numbering (1..3) and button numbering (1..N), independent of which spa switches are
		// bus-attached -- so validate against those, not against any decoded remote.
		if ((switch_number < 1) || (switch_number > MAX_SWITCH_NUMBER) ||
			(button_number < 1) || (button_number > MAX_BUTTON_NUMBER) ||
			function.empty())
		{
			return AssignResult::InvalidRequest;
		}

		if (nullptr == m_EquipmentHub)
		{
			return AssignResult::NotAvailable;
		}

		// The menus show only the name, so nobody can tell which of the auxiliaries the button gets. A
		// wrong one operates the wrong equipment.
		if (IsNameOfSeveralAuxillaries(function))
		{
			LogWarning(Channel::Web, std::format("SpasideRemoteController: more than one auxiliary has the name '{}', so switch {} button {} stays as it is", function, switch_number, button_number));
			return AssignResult::AmbiguousFunction;
		}

		// Collect every controller that can program assignments (OneTouch / iAQ) and order them by
		// ControllerPriority (lowest value wins, mirroring CommandDispatcher::FindCapable). We then
		// try them in order and FALL THROUGH past any that returns NotSupported: a higher-priority
		// controller that is present but cannot perform THIS action (e.g. an iAQ whose per-button
		// function-write isn't decoded) must not shadow a lower-priority one that can (the OneTouch).
		std::vector<std::pair<Capabilities::ActuationPriority, Capabilities::SpaSwitchConfigurator*>> configurators;
		m_EquipmentHub->ForEachDevice([&configurators](Interfaces::IDevice& device)
		{
			if (auto* candidate = dynamic_cast<Capabilities::SpaSwitchConfigurator*>(&device); nullptr != candidate)
			{
				configurators.emplace_back(candidate->ControllerPriority(), candidate);
			}
		});

		if (configurators.empty())
		{
			LogWarning(Channel::Web, std::format("SpasideRemoteController: no controller can program spa-switch assignments (switch {} button {} -> '{}')", switch_number, button_number, function));
			return AssignResult::NotAvailable;
		}

		std::ranges::stable_sort(configurators,
			[](const auto& a, const auto& b) { return static_cast<int>(a.first) < static_cast<int>(b.first); });

		LogInfo(Channel::Web, std::format("SpasideRemoteController: programming switch {} button {} -> '{}' ({} candidate controller(s))", switch_number, button_number, function, configurators.size()));
		for (const auto& [priority, configurator] : configurators)
		{
			switch (configurator->SetSpaSwitchAssignment(switch_number, button_number, function))
			{
			case Capabilities::ActuationResult::Accepted:      return AssignResult::Accepted;
			case Capabilities::ActuationResult::InvalidValue:
			case Capabilities::ActuationResult::MappingFailed: return AssignResult::InvalidRequest;
			case Capabilities::ActuationResult::Busy:          return AssignResult::Busy;
			case Capabilities::ActuationResult::NotSupported:
			default:
				// This controller can't do it; try the next-lower-priority configurator.
				continue;
			}
		}

		// Every present controller reported NotSupported (e.g. an iAQ-only system whose function-write
		// isn't decoded, or no emulated controller to transmit) -- the action is genuinely unavailable.
		LogWarning(Channel::Web, std::format("SpasideRemoteController: no controller could program switch {} button {} -> '{}' (all reported NotSupported)", switch_number, button_number, function));
		return AssignResult::NotAvailable;
	}

	std::vector<std::string> SpasideRemoteController::AvailableFunctions() const
	{
		// Union the assignable-function lists of every connected configurator (OneTouch / iAQ),
		// ordered by ControllerPriority (lowest first, as in SetButtonAssignment), deduping while
		// preserving first-seen order. Both currently return the same canonical list, so in practice
		// this yields that list; the dedup keeps it stable if a controller ever reports a richer set.
		std::vector<std::string> functions;

		if (nullptr == m_EquipmentHub)
		{
			return functions;
		}

		std::vector<std::pair<Capabilities::ActuationPriority, Capabilities::SpaSwitchConfigurator*>> configurators;
		m_EquipmentHub->ForEachDevice([&configurators](Interfaces::IDevice& device)
		{
			if (auto* candidate = dynamic_cast<Capabilities::SpaSwitchConfigurator*>(&device); nullptr != candidate)
			{
				configurators.emplace_back(candidate->ControllerPriority(), candidate);
			}
		});

		std::ranges::stable_sort(configurators,
			[](const auto& a, const auto& b) { return static_cast<int>(a.first) < static_cast<int>(b.first); });

		for (const auto& [priority, configurator] : configurators)
		{
			for (auto& fn : configurator->AvailableFunctions())
			{
				if (std::ranges::find(functions, fn) == functions.end())
				{
					functions.push_back(std::move(fn));
				}
			}
		}

		return functions;
	}

	Capabilities::SpaLinkConfigurator* SpasideRemoteController::FindSpaLinkConfigurator() const
	{
		Capabilities::SpaLinkConfigurator* found{ nullptr };

		if (nullptr != m_EquipmentHub)
		{
			m_EquipmentHub->ForEachDevice([&found](Interfaces::IDevice& device)
			{
				auto* candidate = dynamic_cast<Capabilities::SpaLinkConfigurator*>(&device);
				if ((nullptr == found) && (nullptr != candidate) && candidate->CanEditSpaLink())
				{
					found = candidate;
				}
			});
		}

		return found;
	}

	bool SpasideRemoteController::CanEditSpaLink() const
	{
		return nullptr != FindSpaLinkConfigurator();
	}

	Interfaces::ISpasideRemoteController::AssignResult SpasideRemoteController::ReadSpaLink()
	{
		auto* configurator = FindSpaLinkConfigurator();
		return (nullptr == configurator) ? AssignResult::NotAvailable : ToAssignResult(configurator->ReadSpaLink());
	}

	Interfaces::ISpasideRemoteController::AssignResult SpasideRemoteController::SetSpaLinkButtons(const std::map<uint8_t, std::string>& buttons)
	{
		auto* configurator = FindSpaLinkConfigurator();
		return (nullptr == configurator) ? AssignResult::NotAvailable : ToAssignResult(configurator->SetSpaLinkButtons(buttons));
	}

}
// namespace AqualinkAutomate::Devices
