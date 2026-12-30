#include <set>
#include <string>

#include <boost/algorithm/string/trim.hpp>

#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/device_graph/device_names.h"
#include "utility/case_insensitive_comparision.h"

namespace AqualinkAutomate::Kernel
{

	bool IsSharedAuxillaryName(const DevicesGraph& devices, std::string_view label)
	{
		using AuxillaryTraitsTypes::HardwareLabelTrait;
		using AuxillaryTraitsTypes::LabelTrait;

		const auto wanted = boost::algorithm::trim_copy(std::string{ label });

		// Count the auxiliaries and not the devices: an auxiliary can have two devices for a short time.
		std::set<std::string> hardware_labels;
		for (const auto& device : devices.FindByTrait(HardwareLabelTrait{}))
		{
			const auto device_label = device->AuxillaryTraits.TryGet(LabelTrait{});
			const auto hardware_label = device->AuxillaryTraits.TryGet(HardwareLabelTrait{});
			if (device_label.has_value() && hardware_label.has_value() && Utility::EqualsCaseInsensitive(boost::algorithm::trim_copy(device_label.value()), wanted))
			{
				hardware_labels.insert(hardware_label.value());
			}
		}
		return hardware_labels.size() > 1;
	}

}
// namespace AqualinkAutomate::Kernel
