#include <format>
#include <functional>
#include <optional>
#include <source_location>
#include <string>
#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "devices/device_status.h"
#include "devices/lights_device.h"
#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_devices/light_description.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{
	namespace
	{
		std::string MakeLightLabel(uint8_t device_id)
		{
			return std::format("Light 0x{:02x}", device_id);
		}

		constexpr Kernel::AuxillaryStatuses ConvertToAuxillaryStatus(Messages::LightStates state)
		{
			switch (state)
			{
			case Messages::LightStates::On:  return Kernel::AuxillaryStatuses::On;
			case Messages::LightStates::Off: return Kernel::AuxillaryStatuses::Off;
			default:                         return Kernel::AuxillaryStatuses::Unknown;
			}
		}

		Kernel::LightDescription DescribeLight(std::optional<uint8_t> brightness_percent)
		{
			return Kernel::LightDescription{ .Type = Kernel::LightTypes::ColourLight, .HasBrightness = true, .BrightnessPercent = brightness_percent };
		}
	}
	// namespace

	LightsDevice::LightsDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator, std::optional<Auxillaries::JandyAuxillaryIds> driving_relay) :
		JandyDevice(device_id),
		Capabilities::Restartable(LIGHTS_TIMEOUT_DURATION),
		Capabilities::CommsReporting(Capabilities::CommsDeviceKind::Light, device_id->Id()()),
		m_DataHub(hub_locator.Find<Kernel::DataHub>()),
		m_DrivingRelay(driving_relay)
	{
		// The slots cannot filter on our id: a reply goes to the controller, and a poll of a different
		// device ends our turn to reply.
		m_SlotManager.RegisterSlot<Messages::IAQMessage_Poll>(std::bind_front(&LightsDevice::Slot_Light_Poll, this));
		m_SlotManager.RegisterSlot<Messages::LightMessage_Status>(std::bind_front(&LightsDevice::Slot_Light_Status, this));
	}

	nlohmann::json LightsDevice::DescribeReadings() const
	{
		return
		{
			{ "on", IsOn() },
			{ "brightness_percent", m_Brightness.first }
		};
	}

	void LightsDevice::WatchdogTimeoutOccurred()
	{
		LogWarning(Channel::Devices, [this]() { return std::format("Lights (0x{:02x}): Watchdog timeout occurred - marking device as having lost communications.", DeviceId().Id()()); });

		Status(Devices::DeviceStatus_LostComms{});
		ReportCommsLost();

		// Reflect the loss of communications in the DataHub auxillary trait so the
		// API / MQTT layers observe the light as no-longer-known rather than stuck On.
		if (m_DataHub)
		{
			using namespace Kernel::AuxillaryTraitsTypes;

			const auto label = MakeLightLabel(DeviceId().Id()());
			if (auto lights = m_DataHub->Devices.FindByLabel(label); !lights.empty())
			{
				lights.front()->AuxillaryTraits.Set(AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::Unknown);
				m_DataHub->UpdateLight(lights.front(), DescribeLight(std::nullopt));
			}
		}
	}

	LightsDevice::TimestampedState LightsDevice::LightState() const
	{
		return m_LightState;
	}

	LightsDevice::TimestampedBrightness LightsDevice::Brightness() const
	{
		return m_Brightness;
	}

	bool LightsDevice::IsOn() const
	{
		return Messages::LightStates::On == m_LightState.first;
	}

	void LightsDevice::Slot_Light_Poll(const Messages::IAQMessage_Poll& msg)
	{
		// The watchdog is not kicked here: the controller also polls a light that does not exist.
		m_AwaitingReply = (msg.Destination().Id() == DeviceId().Id());
	}

	void LightsDevice::Slot_Light_Status(const Messages::LightMessage_Status& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("LightsDevice::Slot_Light_Status", std::source_location::current());

		if (!std::exchange(m_AwaitingReply, false))
		{
			return;
		}

		LogDebug(Channel::Devices, [this, &msg]() { return std::format("Lights (0x{:02x}): {}", DeviceId().Id()(), msg.ToString()); });

		m_LightState = std::make_pair(msg.State(), std::chrono::system_clock::now());
		m_Brightness = std::make_pair(msg.Brightness(), std::chrono::system_clock::now());

		PushStateToDataHub(msg);

		Status(Devices::DeviceStatus_Normal{});

		// Kick the watchdog to indicate that this device is alive.
		Restartable::Kick();
		ReportCommsActive();
	}

	void LightsDevice::EnsureLightDeviceExists() const
	{
		if (!m_DataHub)
		{
			return;
		}

		using namespace Kernel::AuxillaryTraitsTypes;

		const auto label = MakeLightLabel(DeviceId().Id()());
		if (!m_DataHub->Devices.FindByLabel(label).empty())
		{
			return;
		}

		LogInfo(Channel::Devices, [&label]() { return std::format("LightsDevice: Creating light device '{}' from Jandy wire data", label); });

		auto ptr = std::make_shared<Kernel::AuxillaryDevice>(AuxillaryTypes::Light, label);
		ptr->AuxillaryTraits.Set(AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::Unknown);
		m_DataHub->Devices.Add(std::move(ptr));
	}

	void LightsDevice::LinkToDrivingRelay(const std::shared_ptr<Kernel::AuxillaryDevice>& light) const
	{
		using namespace Kernel::AuxillaryTraitsTypes;

		if (!m_DrivingRelay.has_value() || light->AuxillaryTraits.Has(DrivingRelayTrait{}))
		{
			return;
		}

		// Link only once the relay has been discovered, so a light is never offered as
		// switchable when there is no relay to send the command to.
		if (const auto relay = m_DataHub->Devices.FindById(Auxillaries::AuxStableId(m_DrivingRelay.value())); nullptr != relay)
		{
			light->AuxillaryTraits.Set(DrivingRelayTrait{}, relay->Id());
			LogInfo(Channel::Devices, [this]() { return std::format("Lights (0x{:02x}): switched by {}", DeviceId().Id()(), magic_enum::enum_name(m_DrivingRelay.value())); });
		}
	}

	void LightsDevice::PushStateToDataHub(const Messages::LightMessage_Status& msg) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("LightsDevice::PushStateToDataHub", std::source_location::current());

		if (!m_DataHub)
		{
			return;
		}

		using namespace Kernel::AuxillaryTraitsTypes;

		EnsureLightDeviceExists();

		const auto label = MakeLightLabel(DeviceId().Id()());
		auto lights = m_DataHub->Devices.FindByLabel(label);
		if (lights.empty())
		{
			return;
		}

		const auto& device = lights.front();
		device->AuxillaryTraits.Set(AuxillaryStatusTrait{}, ConvertToAuxillaryStatus(msg.State()));
		m_DataHub->UpdateLight(device, DescribeLight(msg.Brightness()));
		LinkToDrivingRelay(device);
	}

}
// namespace AqualinkAutomate::Devices
