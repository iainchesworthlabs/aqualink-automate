#pragma once

#include <boost/units/static_constant.hpp>
#include <boost/units/systems/si.hpp>
#include <boost/units/systems/si/prefixes.hpp>

namespace AqualinkAutomate::Units
{

    using millivolt_unit = boost::units::make_scaled_unit<boost::units::si::electric_potential, boost::units::scale<10, boost::units::static_rational< -3>>>::type;
    using volt_unit = boost::units::make_scaled_unit<boost::units::si::electric_potential, boost::units::scale<10, boost::units::static_rational< 0>>>::type;

    BOOST_UNITS_STATIC_CONSTANT(millivolt, millivolt_unit);
    BOOST_UNITS_STATIC_CONSTANT(millivolts, millivolt_unit);
    BOOST_UNITS_STATIC_CONSTANT(volt, volt_unit);
    BOOST_UNITS_STATIC_CONSTANT(volts, volt_unit);

    using millivolt_quantity = boost::units::quantity<millivolt_unit>;
    using volt_quantity = boost::units::quantity<volt_unit>;

    using voltage = volt_quantity;

}
// namespace AqualinkAutomate::Units
