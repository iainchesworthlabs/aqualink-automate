#include <format>
#include <functional>
#include <optional>
#include <source_location>
#include <string>

#include <magic_enum/magic_enum.hpp>

#include "devices/device_status.h"
#include "devices/laminar_controller_device.h"
#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_devices/stable_id.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Kernel::AuxillaryTraitsTypes;

namespace AqualinkAutomate::Devices
{

	LaminarControllerDevice::LaminarControllerDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator) :
		JandyDevice(device_id),
		Capabilities::Restartable(LAMINAR_TIMEOUT_DURATION),
		m_DataHub(hub_locator.Find<Kernel::DataHub>())
	{
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::AquariteMessage_Percent>(std::bind_front(&LaminarControllerDevice::Slot_Pattern, this), (*device_id)());
	}

	const std::optional<Kernel::LightPatterns>& LaminarControllerDevice::Pattern() const
	{
		return m_Pattern;
	}

	nlohmann::json LaminarControllerDevice::DescribeDiagnostics() const
	{
		if (!m_Pattern.has_value())
		{
			return nullptr;
		}

		return
		{
			{ "device_type", "LaminarController" },
			{ "device_id", std::format("0x{:02x}", DeviceId().Id()()) },
			{ "is_emulated", false },
			{ "emulation_suppressed", false },
			{ "readings", { { "light_pattern", std::string(magic_enum::enum_name(*m_Pattern)) } } }
		};
	}

	void LaminarControllerDevice::WatchdogTimeoutOccurred()
	{
		if (!m_Pattern.has_value())
		{
			return;
		}

		LogInfo(Channel::Devices, [this]() { return std::format("Laminar controller (0x{:02x}): the panel sends no pattern any more", DeviceId().Id()()); });

		Status(Devices::DeviceStatus_LostComms{});
		m_Pattern.reset();
		Publish();
	}

	void LaminarControllerDevice::Slot_Pattern(const Messages::AquariteMessage_Percent& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("LaminarControllerDevice::Slot_Pattern", std::source_location::current());

		const auto pattern = magic_enum::enum_cast<Kernel::LightPatterns>(msg.GeneratingPercentage());
		if (!pattern.has_value())
		{
			LogDebug(Channel::Devices, [this, &msg]() { return std::format("Laminar controller (0x{:02x}): unknown pattern {}", DeviceId().Id()(), msg.GeneratingPercentage()); });
			return;
		}

		Restartable::Kick();
		Status(Devices::DeviceStatus_Normal{});

		if (m_Pattern != pattern)
		{
			LogDebug(Channel::Devices, [this, &pattern]() { return std::format("Laminar controller (0x{:02x}): pattern {}", DeviceId().Id()(), magic_enum::enum_name(pattern.value())); });
			m_Pattern = pattern;
			Publish();
		}
	}

	std::shared_ptr<Kernel::AuxillaryDevice> LaminarControllerDevice::ResolveLight() const
	{
		// The id comes from the bus address, so the entry keeps its identity across restarts.
		const auto stable_id = Kernel::DeriveStableUuid(std::format("jandy:laminar:{:02x}", DeviceId().Id()()));

		auto light = m_DataHub->Devices.FindById(stable_id);
		if (nullptr == light)
		{
			light = std::make_shared<Kernel::AuxillaryDevice>(stable_id);
			light->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Light);
			light->AuxillaryTraits.Set(LabelTrait{}, std::string{ "Laminar Pulse" });
			light->AuxillaryTraits.Set(AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::Unknown);
			m_DataHub->Devices.Add(light);
		}
		return light;
	}

	void LaminarControllerDevice::Publish() const
	{
		if (!m_DataHub)
		{
			return;
		}

		const auto light = ResolveLight();

		auto status = Kernel::AuxillaryStatuses::Unknown;
		if (m_Pattern.has_value())
		{
			status = (Kernel::LightPatterns::NoPulse == m_Pattern) ? Kernel::AuxillaryStatuses::Off : Kernel::AuxillaryStatuses::On;
		}
		light->AuxillaryTraits.Set(AuxillaryStatusTrait{}, status);

		m_DataHub->UpdateLight(light, Kernel::LightDescription::Laminar(m_Pattern));
		m_DataHub->EmitButtonStateChange(light->Id(), ConvertStatusToString(light), light->AuxillaryTraits.TryGet(LabelTrait{}).value_or(std::string{}));
	}

}
// namespace AqualinkAutomate::Devices
