#include <boost/test/unit_test.hpp>

#include "jandy/startup/jandy_panel_features.h"

using namespace AqualinkAutomate::Jandy::Startup;

BOOST_AUTO_TEST_SUITE(Jandy_Panel_Features_TestSuite)

BOOST_AUTO_TEST_CASE(Revisions_AreComparedByTheirCompleteText)
{
	const auto is_before = [](const char* earlier, const char* later)
	{
		return ParsePanelRevision(earlier) < ParsePanelRevision(later);
	};

	BOOST_CHECK(is_before("REV M", "REV MMM"));
	BOOST_CHECK(is_before("REV MMM", "REV N"));
	BOOST_CHECK(is_before("REV T", "REV T.0.1"));
	BOOST_CHECK(is_before("REV T.0.1", "REV T.2"));
	BOOST_CHECK(is_before("REV T.2", "REV T.2g"));
	BOOST_CHECK(is_before("REV T.9", "REV T.10"));
	BOOST_CHECK(is_before("REV Y", "REV Yg"));
	BOOST_CHECK(ParsePanelRevision("REV T") == ParsePanelRevision("t"));

	BOOST_CHECK(!ParsePanelRevision("").has_value());
	BOOST_CHECK(!ParsePanelRevision("REV").has_value());
	BOOST_CHECK(!ParsePanelRevision("1234").has_value());

	// Rows of the menus of the panel
	BOOST_CHECK(!ParsePanelRevision("OneTouch       >").has_value());
	BOOST_CHECK(!ParsePanelRevision("Spa Switch     >").has_value());
}

BOOST_AUTO_TEST_CASE(AFeature_NeedsItsMinimumRevision)
{
	using enum PanelFeature;

	BOOST_CHECK(FeatureSupport::Supported == SupportFor(AddressedPumps, "REV W"));
	BOOST_CHECK(FeatureSupport::Supported == SupportFor(AddressedPumps, "REV Yg"));
	BOOST_CHECK(FeatureSupport::TooOld == SupportFor(AddressedPumps, "REV T.2"));
	BOOST_CHECK(FeatureSupport::RevisionUnknown == SupportFor(AddressedPumps, ""));

	BOOST_CHECK(IsFeatureUsable(DirectSetpoints, "REV T"));
	BOOST_CHECK(!IsFeatureUsable(DirectSetpoints, "REV S"));
}

// The app sees from the bus if a Serial Adapter works. It must not add a panel on a guess.
BOOST_AUTO_TEST_CASE(AnUnknownRevision_PermitsOnlySafeFeatures)
{
	using enum PanelFeature;

	BOOST_CHECK(IsFeatureUsable(SerialAdapter, ""));
	BOOST_CHECK(IsFeatureUsable(OneTouch, ""));
	BOOST_CHECK(!IsFeatureUsable(FastTouchPanel, ""));
	BOOST_CHECK(!IsFeatureUsable(DirectSetpoints, ""));
}

BOOST_AUTO_TEST_CASE(TheRevisionDecides_UnlessThePersonDoes)
{
	using enum AqualinkAutomate::Kernel::FeatureSwitch;
	using enum PanelFeature;

	BOOST_CHECK(IsFeatureOn(Auto, ClockCorrection, "REV MMM", false));
	BOOST_CHECK(!IsFeatureOn(Auto, ClockCorrection, "REV H", false));
	BOOST_CHECK(!IsFeatureOn(Auto, ClockCorrection, "", false));
	BOOST_CHECK(IsFeatureOn(Auto, ChangeNotices, "REV T.2", false));

	BOOST_CHECK(IsFeatureOn(On, ChangeNotices, "REV MMM", false));
	BOOST_CHECK(!IsFeatureOn(Off, ChangeNotices, "REV T", false));

	// Beside a real iAqualink, only the person can turn on what takes its status pages.
	for (const auto feature : { DirectSetpoints, DirectSwitching, ChangeNotices, DirectLights })
	{
		BOOST_CHECK(!IsFeatureOn(Auto, feature, "REV T", true));
		BOOST_CHECK(IsFeatureOn(On, feature, "REV T", true));
	}
	// The touch panel alone takes no pages, which is proved on REV T.
	BOOST_CHECK(IsFeatureOn(Auto, FastTouchPanel, "REV T", true));
	BOOST_CHECK(IsFeatureOn(Auto, FastTouchPanel, "REV W", true));
	BOOST_CHECK(!IsFeatureOn(Auto, FastTouchPanel, "REV S", true));
	BOOST_CHECK(IsFeatureOn(Auto, FastTouchPanel, "REV S", false));
	BOOST_CHECK(DisturbsRealIAqualink(FastTouchPanel, ""));
	BOOST_CHECK(IsFeatureOn(Auto, ClockCorrection, "REV T", true));
	BOOST_CHECK(IsFeatureOn(Auto, SpaLinkEditing, "REV T", true));

	// No minimum is later than the revision that proves the feature.
	for (const auto feature : { SerialAdapter, OneTouch, AqualinkTouch, FastTouchPanel, DirectSetpoints, DirectSwitching, ChangeNotices, ClockCorrection, SpaLinkEditing })
	{
		BOOST_CHECK(FeatureEvidence::TestedOnPanel == ProofOf(feature).evidence);
		BOOST_CHECK(FeatureSupport::Supported == SupportFor(feature, ProofOf(feature).revision));
	}
}

BOOST_AUTO_TEST_SUITE_END()
