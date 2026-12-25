#pragma once

#include <memory>
#include <string>
#include <vector>

#include "kernel/auxillary_devices/auxillary_device.h"


namespace AqualinkAutomate::Mqtt
{

	/// The name and topic key of one device. The status publisher, the Home Assistant discovery
	/// layer and the command router all use this, so that they always mean the same device.
	struct DeviceIdentity
	{
		std::shared_ptr<Kernel::AuxillaryDevice> device;
		std::string slug;  // topic key, e.g. "pool_light"
		std::string name;  // display name, e.g. "Pool Light"
	};

	/// Give each labelled device a topic key and a name. Devices with no label are left out.
	///
	/// The panel lets the user give several circuits the same label. The circuit with the lowest
	/// hardware label (Aux2 before Aux3) keeps the plain key, and each of the others adds its
	/// hardware label: "swim_jet", "swim_jet_aux3". Devices that have no hardware label to tell
	/// them apart share one key.
	[[nodiscard]] std::vector<DeviceIdentity> IdentifyDevices(const std::vector<std::shared_ptr<Kernel::AuxillaryDevice>>& devices);

}
// namespace AqualinkAutomate::Mqtt
