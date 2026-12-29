#include <string>
#include <vector>

#include <boost/algorithm/string/predicate.hpp>
#include <boost/any.hpp>
#include <boost/program_options/value_semantic.hpp>

#include "logging/logging_channels.h"
#include "options/validators/feature_switch_validator.h"
#include "options/validators/validate_enum_option.h"

namespace AqualinkAutomate::Kernel
{

	void validate(boost::any& v, std::vector<std::string> const& values, FeatureSwitch* /* target_type */, int)
	{
		const std::string& value = boost::program_options::validators::get_single_string(values);
		if (boost::iequals(value, "true") || (value == "1") || boost::iequals(value, "yes"))
		{
			boost::program_options::validators::check_first_occurrence(v);
			v = boost::any(FeatureSwitch::On);
		}
		else if (boost::iequals(value, "false") || (value == "0") || boost::iequals(value, "no"))
		{
			boost::program_options::validators::check_first_occurrence(v);
			v = boost::any(FeatureSwitch::Off);
		}
		else
		{
			Options::Validators::ValidateEnumOption<FeatureSwitch>(v, values, Logging::Channel::Main, "feature switch");
		}
	}

}
// namespace AqualinkAutomate::Kernel
