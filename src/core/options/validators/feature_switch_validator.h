#pragma once

#include <string>
#include <vector>

#include <boost/any.hpp>

#include "kernel/feature_switch.h"

// Boost.Program_options needs the validator in the namespace of the validated type.
namespace AqualinkAutomate::Kernel
{

	// "auto", "on" or "off". These were flags before, so "true" and "false" from a config file are also valid.
	void validate(boost::any& v, std::vector<std::string> const& values, FeatureSwitch*, int);

}
// namespace AqualinkAutomate::Kernel
