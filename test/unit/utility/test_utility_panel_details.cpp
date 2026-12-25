#include <chrono>
#include <string>

#include <boost/test/unit_test.hpp>

#include "jandy/utility/jandy_pool_configuration_decoder.h"
#include "jandy/utility/panel_date_time.h"
#include "jandy/utility/panel_model.h"
#include "kernel/equipment_versions.h"
#include "kernel/pool_configurations.h"

using namespace AqualinkAutomate;

BOOST_AUTO_TEST_SUITE(TestSuite_PanelDetails)

BOOST_AUTO_TEST_CASE(DateAndTimeText_AreRead)
{
	using namespace std::chrono;

	BOOST_CHECK(Utility::ParsePanelDateTime("  01/18/11 Tue  ", "    7:13 PM     ") == local_days{ year{ 2011 } / January / 18 } + hours{ 19 } + minutes{ 13 });
	BOOST_CHECK(Utility::ParsePanelDateTime("12/25/26 Fri", "12:05 AM") == local_days{ year{ 2026 } / December / 25 } + minutes{ 5 });
	BOOST_CHECK(Utility::ParsePanelDateTime("12/25/26 Fri", "12:05 PM") == local_days{ year{ 2026 } / December / 25 } + hours{ 12 } + minutes{ 5 });
}

BOOST_AUTO_TEST_CASE(OtherText_IsNotADateAndTime)
{
	for (const std::string date : { "", "Paddock Pools", "13/01/26", "02/30/26", "12-25-26", "123/1/26", "12/25" })
	{
		BOOST_TEST_CONTEXT(date)
		{
			BOOST_CHECK(!Utility::ParsePanelDateTime(date, "7:13 PM").has_value());
		}
	}

	for (const std::string time : { "", "Filter Pump OFF", "7:60 PM", "0:10 AM", "13:00 PM", "7:13", "7 PM" })
	{
		BOOST_TEST_CONTEXT(time)
		{
			BOOST_CHECK(!Utility::ParsePanelDateTime("12/25/26 Fri", time).has_value());
		}
	}
}

BOOST_AUTO_TEST_CASE(ModelNumber_GivesTheNameThatThePanelShows)
{
	BOOST_CHECK(Utility::PanelTypeFromModelNumber(6520) == "RS-8 Combo");
	BOOST_CHECK(Utility::PanelTypeFromModelNumber(7217) == "RS-2/14 Dual");
	BOOST_CHECK(!Utility::PanelTypeFromModelNumber(0x1234).has_value());

	BOOST_CHECK(Utility::PoolConfigurationDecoder(std::string{ Utility::PanelTypeFromModelNumber(6526).value() }).Configuration() == Kernel::PoolConfigurations::DualBody_DualEquipment);
}

BOOST_AUTO_TEST_CASE(HelpPageRows_GiveTypeModelAndRevision)
{
	Kernel::EquipmentVersions versions;

	BOOST_CHECK(!Utility::NotePanelDetail(versions, "Interface:?AquaLink Touch"));
	BOOST_CHECK(Utility::NotePanelDetail(versions, "Model:?RS-8 Combo"));
	BOOST_CHECK(Utility::NotePanelDetail(versions, "AquaLink:\tREV T"));
	BOOST_CHECK(Utility::NotePanelDetail(versions, "CPU p/n:?B0029221"));
	BOOST_CHECK(!Utility::NotePanelDetail(versions, "TL Rev:?"));
	BOOST_CHECK(!Utility::NotePanelDetail(versions, " "));

	BOOST_CHECK_EQUAL(versions.Get("Type"), "RS-8 Combo");
	BOOST_CHECK_EQUAL(versions.Get("Revision"), "REV T");
	BOOST_CHECK_EQUAL(versions.Get("Model"), "B0029221");
	BOOST_CHECK_EQUAL(versions.Fields.size(), 3u);
}

BOOST_AUTO_TEST_CASE(HelpPageRows_WithOtherText_HaveNoEffect)
{
	Kernel::EquipmentVersions versions;

	versions.Set("Type", "RS-8 Combo");
	versions.Set("Revision", "REV T");
	BOOST_CHECK(!Utility::NotePanelDetail(versions, "Model:?Cover-Pools"));
	BOOST_CHECK(!Utility::NotePanelDetail(versions, "AquaLink:?OneTouch"));
	BOOST_CHECK_EQUAL(versions.Get("Type"), "RS-8 Combo");
	BOOST_CHECK_EQUAL(versions.Get("Revision"), "REV T");

	BOOST_CHECK(Utility::IsPanelType("RS-2/14 Dual"));
	BOOST_CHECK(Utility::IsPanelType("PD-8 Only"));
	BOOST_CHECK(!Utility::IsPanelType("RS-"));
	BOOST_CHECK(!Utility::IsPanelType("RS InterLink"));
}

BOOST_AUTO_TEST_CASE(HelpPageRevision_KeepsAMoreExactOne)
{
	Kernel::EquipmentVersions versions;

	versions.Set("Revision", "REV T.0.1");
	Utility::NotePanelDetail(versions, "AquaLink:?REV T");
	BOOST_CHECK_EQUAL(versions.Get("Revision"), "REV T.0.1");

	Utility::NotePanelDetail(versions, "AquaLink:?REV W");
	BOOST_CHECK_EQUAL(versions.Get("Revision"), "REV W");
}

BOOST_AUTO_TEST_SUITE_END()
