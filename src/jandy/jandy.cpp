#include <chrono>
#include <memory>

#include "logging/logging.h"
#include "profiling/profiling.h"

#include "kernel/data_hub.h"
#include "devices/iaq_device.h"
#include "devices/keypad_device.h"
#include "devices/onetouch_device.h"
#include "devices/pda_device.h"
#include "devices/serial_adapter_device.h"
#include "devices/spaside_remote_device.h"
#include "interfaces/iequipmentdiscoverycontroller.h"
#include "options/options_developer_options.h"
#include "options/options_jandy.h"
#include "options/options_serial_options.h"
#include "equipment/jandy_equipment.h"
#include "jandy.h"

using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Profiling;

namespace AqualinkAutomate::Jandy
{

	void Initialise(Kernel::HubLocator& /*hub_locator*/)
	{
		// Intentionally empty: the Jandy subsystem performs no work at the
		// Initialise phase; all setup happens in Configure() once settings
		// are available.
	}

	void Configure(Kernel::HubLocator& hub_locator, const AqualinkAutomate::Options::Settings& settings)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("Jandy::Initialise", std::source_location::current());

		auto jandy_settings_result = settings.Get<Jandy::Options::JandySettings>();
		if (!jandy_settings_result)
		{
			LogError(Channel::Main, "Failed to retrieve Jandy settings; Jandy equipment will not be configured");
			return;
		}

		const auto& jandy_settings = jandy_settings_result.value().get();

		auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();
		if (nullptr == equipment_hub)
		{
			LogError(Channel::Main, "Failed to locate EquipmentHub; Jandy equipment will not be configured");
			return;
		}

		//---------------------------------------------------------------------
		// JANDY EQUIPMENT
		//---------------------------------------------------------------------

		LogInfo(Channel::Main, "Starting AqualinkAutomate::JandyEquipment...");

		bool decode_to_master = false;
		if (auto dev_settings_result = settings.Get<AqualinkAutomate::Options::Developer::DeveloperSettings>(); dev_settings_result)
		{
			decode_to_master = dev_settings_result.value().get().decode_to_master_enabled;
			if (decode_to_master)
			{
				LogInfo(Channel::Main, "Developer: decode-to-master enabled; frames addressed to the master (0x00) will be decoded and logged on Channel::Messages (observe-only)");
			}
		}

		const Equipment::ExtraPanels extra_panels
		{
			.fast_touch = jandy_settings.fast_touch_panel && !jandy_settings.disable_emulation,
			.direct_setpoints = jandy_settings.one_message_setpoints && !jandy_settings.disable_emulation,
			.direct_switching = jandy_settings.one_message_switching && !jandy_settings.disable_emulation,
			.change_notices = jandy_settings.change_notices && !jandy_settings.disable_emulation
		};
		equipment_hub->AddEquipment(std::make_unique<Equipment::JandyEquipment>(hub_locator, decode_to_master, jandy_settings.light_relays, extra_panels));

		if (jandy_settings.disable_emulation)
		{
			auto data_hub = hub_locator.Find<Kernel::DataHub>();
			if (nullptr != data_hub)
			{
				data_hub->EmulationDisabled = true;
				LogInfo(Channel::Main, "Emulation disabled; skipping equipment discovery phase");
			}
		}

		if (const auto serial_settings = settings.Get<AqualinkAutomate::Options::Serial::SerialSettings>();
			serial_settings && serial_settings.value().get().UsingRemoteSerialPort() && !jandy_settings.disable_emulation)
		{
			LogWarning(Channel::Main, "The serial link is a network link, and the app controls the pool through it. If the network is slow, a reply can reach the panel too late and operate the wrong equipment. The app stops for a time when it sees this, but it cannot prevent the first late reply. A USB adapter is safer. To only listen, use --jandy-disable-emulation");

			auto data_hub = hub_locator.Find<Kernel::DataHub>();
			if (nullptr != data_hub)
			{
				data_hub->IsNetworkLink = true;
			}
			if ((nullptr != data_hub) && !jandy_settings.allow_network_queries)
			{
				data_hub->AdapterQueriesLimited = true;
				LogInfo(Channel::Main, "The app sends no routine Serial Adapter queries while an iAqualink reports the same values. To send them, use --jandy-allow-network-queries");
			}
		}

		if (jandy_settings.disable_presence_gating)
		{
			auto data_hub = hub_locator.Find<Kernel::DataHub>();
			if (nullptr != data_hub)
			{
				data_hub->PresenceGatingDisabled = true;
				LogInfo(Channel::Main, "Presence-gating disabled; an emulated Serial Adapter or iAqualink will not auto-suppress on a suspected real one");
			}
		}

		if (jandy_settings.correct_panel_clock)
		{
			auto data_hub = hub_locator.Find<Kernel::DataHub>();
			if (nullptr != data_hub)
			{
				data_hub->CorrectPanelClock = true;
				LogInfo(Channel::Main, "The app sets the clock of the panel to the local time when it is wrong");
			}
		}

		if (jandy_settings.spa_link_editing)
		{
			auto data_hub = hub_locator.Find<Kernel::DataHub>();
			if (nullptr != data_hub)
			{
				data_hub->SpaLinkEditing = true;
				LogInfo(Channel::Main, "A person can change what the buttons of a Spa Link do");
			}
		}

		if (jandy_settings.auto_startup)
		{
			// The JandyStartupService (wired in aqualink-automate.cpp on the io_context) detects
			// the controller from the bus and stands up the emulation dynamically, so skip the
			// static, CLI-configured device set here.
			LogInfo(Channel::Main, "Jandy auto-startup enabled; deferring emulated-device selection to the start-up coordinator");
		}

		if (!jandy_settings.disable_emulation && !jandy_settings.auto_startup)
		{
			for (const auto& [controller_type, device_type] : jandy_settings.emulated_devices)
			{
				LogInfo(Channel::Main, std::format("Enabling controller emulation; type: {}, id: {}", magic_enum::enum_name(controller_type), device_type.Id()));

				auto device_id = std::make_shared<Devices::JandyDeviceType>(device_type);

				using enum Devices::JandyEmulatedDeviceTypes;

				switch (controller_type)
				{
				case OneTouch:
					{
						auto onetouch = std::make_unique<Devices::OneTouchDevice>(device_id, hub_locator, true);
						onetouch->EnableChlorinatorSetpointRefresh(std::chrono::seconds{ jandy_settings.chlorinator_setpoint_refresh_interval });

						// Registered here (post-construction), not from inside OneTouchDevice's own
						// constructor -- see the matching comment in jandy_emulated_device_factory.cpp
						// (MakeEmulatedDevice's OneTouch case) for why.
						std::shared_ptr<Interfaces::IEquipmentDiscoveryController> discovery_handle(
							static_cast<Interfaces::IEquipmentDiscoveryController*>(onetouch.get()),
							[](Interfaces::IEquipmentDiscoveryController*) { /* non-owning */ });
						hub_locator.Register<Interfaces::IEquipmentDiscoveryController>(discovery_handle);

						equipment_hub->AddDevice(std::move(onetouch));
					}
					break;

				case RS_Keypad:
					equipment_hub->AddDevice(std::make_unique<Devices::KeypadDevice>(device_id, hub_locator, true));
					break;

				case IAQ:
					equipment_hub->AddDevice(std::make_unique<Devices::IAQDevice>(device_id, hub_locator, true));
					break;

				case PDA:
					equipment_hub->AddDevice(std::make_unique<Devices::PDADevice>(device_id, hub_locator, true));
					break;

				case SerialAdapter:
					equipment_hub->AddDevice(std::make_unique<Devices::SerialAdapterDevice>(device_id, hub_locator, true));
					break;

				case SpasideRemote:
					equipment_hub->AddDevice(std::make_unique<Devices::SpasideRemoteDevice>(device_id, hub_locator, true));
					break;

				case Unknown:
				default:
					LogWarning(Channel::Main, "Unknown emulated device type; cannot create controller device");
				}
			}
		}
	}

}
// namespace AqualinkAutomate::Jandy
