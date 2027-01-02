#include <format>
#include <functional>
#include <source_location>
#include <string>
#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "auxillaries/jandy_auxillary_id.h"
#include "devices/device_status.h"
#include "devices/remote_power_center_device.h"
#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{

	namespace
	{
		constexpr uint8_t FIRST_ADDRESS{ 0x28 };

		std::optional<Auxillaries::JandyAuxillaryIds> RelayAuxillary(uint8_t address, std::size_t relay)
		{
			const auto bank = static_cast<std::size_t>(address - FIRST_ADDRESS);
			constexpr auto first = static_cast<std::size_t>(magic_enum::enum_integer(Auxillaries::JandyAuxillaryIds::Aux_B1));

			// The fourth address has no bank of auxillaries, so this gives nothing for it.
			return magic_enum::enum_cast<Auxillaries::JandyAuxillaryIds>(static_cast<int>(first + (bank * RemotePowerCenterDevice::RELAYS) + relay));
		}
	}
	// anonymous namespace

	RemotePowerCenterDevice::RemotePowerCenterDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator) :
		JandyDevice(device_id),
		m_DataHub(hub_locator.Find<Kernel::DataHub>())
	{
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::JandyMessage_Status>(std::bind_front(&RemotePowerCenterDevice::Slot_Status, this), (*device_id)());
	}

	nlohmann::json RemotePowerCenterDevice::DescribeDiagnostics() const
	{
		const auto index = static_cast<std::size_t>(DeviceId().Id()() - FIRST_ADDRESS) + 1;
		if (!m_DataHub || (index >= m_DataHub->AnsweringPowerCenters.size()) || !m_DataHub->AnsweringPowerCenters[index])
		{
			return nullptr;
		}

		auto relays_on = nlohmann::json::array();
		for (std::size_t relay = 0; relay < RELAYS; ++relay)
		{
			if (m_RelaysOn[relay])
			{
				relays_on.push_back(std::format("{}{}", static_cast<char>('A' + index), relay + 1));
			}
		}

		return
		{
			{ "device_type", "RemotePowerCenter" },
			{ "device_id", std::format("0x{:02x}", DeviceId().Id()()) },
			{ "is_emulated", false },
			{ "emulation_suppressed", false },
			{ "readings", { { "relays_on", std::move(relays_on) } } }
		};
	}

	void RemotePowerCenterDevice::Slot_Status(const Messages::JandyMessage_Status& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("RemotePowerCenterDevice::Slot_Status", std::source_location::current());

		using namespace Kernel::AuxillaryTraitsTypes;

		const auto picture = SerialAdapter::LightPicture::Decode(msg.RawPayload());
		if (!picture.has_value() || !m_DataHub)
		{
			return;
		}

		Status(Devices::DeviceStatus_Normal{});

		for (std::size_t relay = 0; relay < RELAYS; ++relay)
		{
			const auto light = picture->At(static_cast<std::uint8_t>(FIRST_RELAY_LIGHT + relay));
			if (SerialAdapter::LightState::Flashing == light)
			{
				continue;
			}

			m_RelaysOn[relay] = (SerialAdapter::LightState::On == light);

			if (m_AppliedLights[relay] == light)
			{
				continue;
			}

			const auto aux_id = RelayAuxillary(DeviceId().Id()(), relay);
			const auto device = aux_id.has_value() ? m_DataHub->Devices.FindById(Auxillaries::AuxStableId(aux_id.value())) : nullptr;
			if (nullptr == device)
			{
				continue;
			}

			m_AppliedLights[relay] = light;

			const auto status = (SerialAdapter::LightState::On == light) ? Kernel::AuxillaryStatuses::On : Kernel::AuxillaryStatuses::Off;
			LogDebug(Channel::Devices, [this, &aux_id, &status]() { return std::format("Remote power center (0x{:02x}): {} is {}", DeviceId().Id()(), magic_enum::enum_name(aux_id.value()), magic_enum::enum_name(status)); });

			device->AuxillaryTraits.Set(AuxillaryStatusTrait{}, status);
			m_DataHub->EmitButtonStateChange(device->Id(), ConvertStatusToString(device), device->AuxillaryTraits.TryGet(LabelTrait{}).value_or(std::string{}));
		}
	}

}
// namespace AqualinkAutomate::Devices
