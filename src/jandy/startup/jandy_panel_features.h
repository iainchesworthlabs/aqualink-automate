#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "kernel/feature_switch.h"

namespace AqualinkAutomate::Jandy::Startup
{

	// The complete software revision of a panel, so that two revisions with the same letter can be
	// compared: M < MMM, T < T.0.1 < T.2 < T.2g, and Y < Yg. The members are in order of importance.
	struct PanelRevision
	{
		char Letter{ '\0' };
		std::uint32_t Repeats{ 0 };             // 0 for "M", 2 for "MMM"
		std::vector<std::uint32_t> Numbers{};   // { 0, 1 } for "T.0.1"
		std::string Suffix{};                   // "G" for "Yg" and "T.2g"

		auto operator<=>(const PanelRevision&) const = default;
	};

	// Read a revision from the text that a panel shows ("REV T.0.1", "Rev Yg", "REV. O.2"). Returns
	// nullopt if the text has no revision letter.
	std::optional<PanelRevision> ParsePanelRevision(std::string_view text);

	// The commands and behaviours that not all panels have. To add one that needs a minimum
	// revision, add it here and to the table in the .cpp file, then ask IsFeatureUsable().
	enum class PanelFeature
	{
		RsKeypad,
		SpaLinkRemote,
		SerialAdapter,
		SerialAdapterLights,      // the equipment lights in each Serial Adapter poll
		OneTouch,
		CpuBoard,
		VariableSpeedPumps,
		ChemlinkChlorinators,
		AqualinkTouch,
		FastTouchPanel,           // one more emulated AqualinkTouch, beside a real iAqualink
		DirectSetpoints,          // temperature set points in one message to an iAqualink
		DirectSwitching,          // on/off commands in one message to an iAqualink
		ChangeNotices,            // the panel reports each change to an iAqualink that asks for it
		DirectLights,             // the level of a dimmer or the colour of a light, in one message to an iAqualink
		IAqualinkCloud,
		AddressedPumps,
		InfiniteWatercolors,
		ClockCorrection,          // the Set Time menu of the OneTouch
		SpaLinkEditing,           // the Spa Link menu of the OneTouch
		LaminarPattern,           // the page of the laminar jets in the menus of the OneTouch
		ChemlinkEditing,          // the ChemLink menu of the OneTouch
		SetPointEditing           // the freeze set point and the second pool set point
	};

	// How we know the first revision of a feature.
	enum class FeatureEvidence
	{
		TestedOnPanel,   // the app used it on a real panel
		Recorded,        // a recording of a real panel shows it
		Claimed          // only a document or a different project says so
	};

	enum class FeatureSupport
	{
		Supported,
		TooOld,
		RevisionUnknown
	};

	// The first revision that has the feature.
	std::string_view MinimumRevision(PanelFeature feature);

	// What the evidence is for the feature, and the revision that it is from.
	struct FeatureProof
	{
		FeatureEvidence evidence{ FeatureEvidence::Claimed };
		std::string_view revision{};
	};
	FeatureProof ProofOf(PanelFeature feature);

	// Compare the revision that the panel shows with the minimum for the feature.
	FeatureSupport SupportFor(PanelFeature feature, std::string_view panel_revision);

	// May the app use the feature? While the revision is not known, the answer comes from the
	// table: "yes" where the app can see from the bus that the feature works, "no" where a wrong
	// guess sends messages that the panel does not expect.
	bool IsFeatureUsable(PanelFeature feature, std::string_view panel_revision);

	// A feature that a person can turn on or off.
	struct SelectableFeature
	{
		PanelFeature feature;
		std::string_view id;       // in the HTTP API
		std::string_view name;     // in the log
		std::string_view option;
		Kernel::FeatureSwitch Kernel::PanelFeatureSwitches::* selected;
	};
	std::span<const SelectableFeature> SelectableFeatures();

	// Does the feature take something that a real iAqualink on the bus needs? The panel sends each
	// status page to only one iAqualink. With one more at 0xA0, a REV T panel sent the pages that the
	// real one asked for to the one of the app, and the real one was offline.
	//
	// The AqualinkTouch alone takes no pages. This is proved only on a REV T panel, so for an earlier
	// or unknown revision the answer is still "yes".
	bool DisturbsRealIAqualink(PanelFeature feature, std::string_view panel_revision);

	// The same as IsFeatureUsable(), but the person can also turn the feature on in each case, or off.
	bool IsFeatureOn(Kernel::FeatureSwitch selected, PanelFeature feature, std::string_view panel_revision, bool has_real_iaqualink);

}
// namespace AqualinkAutomate::Jandy::Startup
