#include <format>

#include <boost/program_options.hpp>

#include "devices/jandy_device_types.h"
#include "logging/logging.h"
#include "options/validators/jandy_device_id_validator.h"
#include "options/validators/jandy_light_relay_validator.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{

	void validate(boost::any& v, std::vector<std::string> const& values, JandyLightRelay* /*target_type*/, int)
	{
		namespace po = boost::program_options;

		static const char SEPARATOR_CHAR = '=';

		po::validators::check_first_occurrence(v);
		const std::string& value = po::validators::get_single_string(values);

		const auto separator = value.find(SEPARATOR_CHAR);
		if (std::string::npos == separator)
		{
			LogDebug(Channel::Main, std::format("Invalid light relay mapping: expected <light id>=<aux> -> {}", value));
			throw po::validation_error(po::validation_error::invalid_option_value);
		}

		boost::any light_value;
		validate(light_value, { value.substr(0, separator) }, static_cast<JandyDeviceId*>(nullptr), 0);
		const auto light = boost::any_cast<JandyDeviceId>(light_value);

		if (DeviceClasses::Jandy_Light != JandyDeviceType(light).Class())
		{
			LogDebug(Channel::Main, std::format("Invalid light relay mapping: not a colour-light controller id -> {}", value));
			throw po::validation_error(po::validation_error::invalid_option_value);
		}

		const auto relay = Auxillaries::ParseAuxId(value.substr(separator + 1));
		if (!relay.has_value())
		{
			LogDebug(Channel::Main, std::format("Invalid light relay mapping: not an aux relay -> {}", value));
			throw po::validation_error(po::validation_error::invalid_option_value);
		}

		v = boost::any(JandyLightRelay{ light, relay.value() });
	}

}
// namespace AqualinkAutomate::Devices
