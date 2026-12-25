#pragma once

#include <boost/units/static_constant.hpp>
#include <boost/units/systems/si.hpp>
#include <boost/units/systems/si/prefixes.hpp>

namespace AqualinkAutomate::Units
{

	using ppm_unit = boost::units::make_scaled_unit<boost::units::si::dimensionless, boost::units::scale<10, boost::units::static_rational<-6>>>::type;

	BOOST_UNITS_STATIC_CONSTANT(ppm, ppm_unit);

	using ppm_quantity = boost::units::quantity<ppm_unit>;

}
// namespace AqualinkAutomate::Units
