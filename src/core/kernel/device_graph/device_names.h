#pragma once

#include <string_view>

#include "kernel/device_graph/device_graph.h"

namespace AqualinkAutomate::Kernel
{

	// Do two or more auxiliaries have this label? The panel allows that, so a label is for people and
	// for the panel's own menus. The app identifies a device by its id.
	bool IsSharedAuxillaryName(const DevicesGraph& devices, std::string_view label);

}
// namespace AqualinkAutomate::Kernel
