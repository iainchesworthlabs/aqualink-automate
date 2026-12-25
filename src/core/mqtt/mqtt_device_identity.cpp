#include <format>
#include <tuple>
#include <utility>

#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "mqtt/mqtt_device_identity.h"
#include "utility/slugify.h"
#include "utility/transparent_string_hash.h"


namespace AqualinkAutomate::Mqtt
{

	namespace
	{
		std::string HardwareLabel(const Kernel::AuxillaryDevice& device)
		{
			return device.AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::HardwareLabelTrait{}).value_or(std::string{});
		}

		/// Order hardware labels as the panel does: Aux2 comes before Aux10, and "" comes first.
		bool ComesBefore(const std::string& lhs, const std::string& rhs)
		{
			return std::forward_as_tuple(lhs.size(), lhs) < std::forward_as_tuple(rhs.size(), rhs);
		}
	}
	// unnamed namespace

	std::vector<DeviceIdentity> IdentifyDevices(const std::vector<std::shared_ptr<Kernel::AuxillaryDevice>>& devices)
	{
		std::vector<DeviceIdentity> identities;
		identities.reserve(devices.size());

		// The hardware label of the circuit that keeps each plain key.
		Utility::StringMap<std::string> owners;

		for (const auto& device : devices)
		{
			if (!device)
			{
				continue;
			}

			auto label = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{});
			if (!label.has_value())
			{
				continue;
			}

			auto slug = Utility::Slugify(label.value());
			auto hardware_label = HardwareLabel(*device);

			if (auto [it, inserted] = owners.try_emplace(slug, hardware_label); !inserted && ComesBefore(hardware_label, it->second))
			{
				it->second = std::move(hardware_label);
			}

			identities.push_back({ device, std::move(slug), std::move(label.value()) });
		}

		for (auto& identity : identities)
		{
			if (const auto hardware_label = HardwareLabel(*identity.device); hardware_label != owners.at(identity.slug))
			{
				identity.slug = std::format("{}_{}", identity.slug, Utility::Slugify(hardware_label));
				identity.name = std::format("{} ({})", identity.name, hardware_label);
			}
		}

		return identities;
	}

}
// namespace AqualinkAutomate::Mqtt
