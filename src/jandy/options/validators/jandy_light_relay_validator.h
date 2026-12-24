#pragma once

#include <string>
#include <vector>

#include <boost/any.hpp>

#include "auxillaries/jandy_auxillary_id.h"
#include "devices/jandy_device_id.h"

namespace AqualinkAutomate::Devices
{

	// Pairs a colour-light controller with the aux relay that switches it. Nothing on the wire
	// states this pairing, so the operator supplies it as "<light id>=<aux>", e.g. "0xf0=Aux3".
	struct JandyLightRelay
	{
		JandyDeviceId Light;
		Auxillaries::JandyAuxillaryIds Relay;
	};

	void validate(boost::any& v, std::vector<std::string> const& values, JandyLightRelay*, int);

}
// namespace AqualinkAutomate::Devices
