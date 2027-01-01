#include "startup/jandy_panel_features.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <iterator>

namespace AqualinkAutomate::Jandy::Startup
{

	namespace
	{

		struct FeatureRule
		{
			PanelFeature feature;
			std::string_view minimum_revision;
			bool usable_when_revision_unknown;
			FeatureProof proof;
		};

		using enum FeatureEvidence;

		// The minimum is the first revision that is known to have the feature. All later revisions have
		// it also. See docs/aqualink_rs_revisions.md for the sources.
		constexpr std::array FEATURE_RULES
		{
			FeatureRule{ PanelFeature::RsKeypad,             "C", true,  { Claimed, "C" } },
			FeatureRule{ PanelFeature::SpaLinkRemote,        "G", true,  { Claimed, "G" } },
			FeatureRule{ PanelFeature::SerialAdapter,        "I", true,  { TestedOnPanel, "T" } },
			FeatureRule{ PanelFeature::SerialAdapterLights,  "I", true,  { TestedOnPanel, "T" } },
			FeatureRule{ PanelFeature::OneTouch,             "I", true,  { TestedOnPanel, "T" } },
			FeatureRule{ PanelFeature::CpuBoard,             "N", false, { Claimed, "N" } },
			FeatureRule{ PanelFeature::VariableSpeedPumps,   "O", false, { Claimed, "O" } },
			FeatureRule{ PanelFeature::ChemlinkChlorinators, "P", false, { Claimed, "P" } },
			FeatureRule{ PanelFeature::AqualinkTouch,        "Q", true,  { TestedOnPanel, "T" } },
			FeatureRule{ PanelFeature::FastTouchPanel,       "Q", false, { TestedOnPanel, "T" } },
			// Not known on R and S, the first revisions with an iAqualink. The app uses a different
			// route if the panel does not do such a command.
			FeatureRule{ PanelFeature::DirectSetpoints,      "T", false, { TestedOnPanel, "T" } },
			FeatureRule{ PanelFeature::DirectSwitching,      "T", false, { TestedOnPanel, "T" } },
			FeatureRule{ PanelFeature::ChangeNotices,        "T", false, { TestedOnPanel, "T" } },
			// Seen only with a T.0.1 panel program in an emulator.
			FeatureRule{ PanelFeature::DirectLights,         "T", false, { Claimed, "T.0.1" } },
			FeatureRule{ PanelFeature::IAqualinkCloud,       "R", false, { Recorded, "T" } },
			FeatureRule{ PanelFeature::AddressedPumps,       "W", false, { Claimed, "W" } },
			FeatureRule{ PanelFeature::InfiniteWatercolors,  "Y", false, { Claimed, "Y" } },
			// These use the menus of the OneTouch.
			FeatureRule{ PanelFeature::ClockCorrection,      "I", false, { TestedOnPanel, "T" } },
			FeatureRule{ PanelFeature::SpaLinkEditing,       "I", false, { TestedOnPanel, "T" } },
			FeatureRule{ PanelFeature::LaminarPattern,       "T", false, { Claimed, "T.0.1" } },  // emulator, as above
			FeatureRule{ PanelFeature::ChemlinkEditing,      "T", false, { Claimed, "T.0.1" } },  // emulator, as above
			FeatureRule{ PanelFeature::SetPointEditing,      "T", false, { Claimed, "T.0.1" } }   // emulator, as above
		};

		using Kernel::PanelFeatureSwitches;

		constexpr std::array SELECTABLE_FEATURES
		{
			SelectableFeature{ PanelFeature::FastTouchPanel,  "fast_touch_panel", "fast touch panel", "jandy-fast-touch-panel", &PanelFeatureSwitches::fast_touch_panel },
			SelectableFeature{ PanelFeature::DirectSetpoints, "direct_setpoints", "one-message set points", "jandy-one-message-setpoints", &PanelFeatureSwitches::direct_setpoints },
			SelectableFeature{ PanelFeature::DirectSwitching, "direct_switching", "one-message on/off commands", "jandy-one-message-switching", &PanelFeatureSwitches::direct_switching },
			SelectableFeature{ PanelFeature::ChangeNotices,   "change_notices", "change notices", "jandy-change-notices", &PanelFeatureSwitches::change_notices },
			SelectableFeature{ PanelFeature::DirectLights,    "direct_lights", "one-message light levels and colours", "jandy-one-message-lights", &PanelFeatureSwitches::direct_lights },
			SelectableFeature{ PanelFeature::ClockCorrection, "clock_correction", "clock correction", "jandy-correct-panel-clock", &PanelFeatureSwitches::clock_correction },
			SelectableFeature{ PanelFeature::SpaLinkEditing,  "spa_link_editing", "Spa Link editing", "jandy-spa-link-editing", &PanelFeatureSwitches::spa_link_editing },
			SelectableFeature{ PanelFeature::LaminarPattern,  "laminar_pattern", "laminar patterns", "jandy-laminar-pattern", &PanelFeatureSwitches::laminar_pattern },
			SelectableFeature{ PanelFeature::ChemlinkEditing, "chemlink_editing", "ChemLink changes", "jandy-chemlink-editing", &PanelFeatureSwitches::chemlink_editing },
			SelectableFeature{ PanelFeature::SetPointEditing, "set_point_editing", "panel set point changes", "jandy-set-point-editing", &PanelFeatureSwitches::set_point_editing }
		};

		const FeatureRule* FindRule(PanelFeature feature)
		{
			const auto rule = std::ranges::find(FEATURE_RULES, feature, &FeatureRule::feature);
			return (FEATURE_RULES.end() != rule) ? std::to_address(rule) : nullptr;
		}

		bool IsLetter(char c)
		{
			return 0 != std::isalpha(static_cast<unsigned char>(c));
		}

		bool IsDigit(char c)
		{
			return 0 != std::isdigit(static_cast<unsigned char>(c));
		}

	}
	// unnamed namespace

	std::optional<PanelRevision> ParsePanelRevision(std::string_view text)
	{
		std::string upper;
		upper.reserve(text.size());
		std::ranges::transform(text, std::back_inserter(upper), [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); });

		// A model number can come before the revision: "B0029221 REV T.0.1".
		constexpr std::string_view REV_TOKEN{ "REV" };
		const auto token = upper.find(REV_TOKEN);
		auto next = std::ranges::find_if(upper.begin() + static_cast<std::ptrdiff_t>((std::string::npos == token) ? 0 : (token + REV_TOKEN.size())), upper.end(), IsLetter);
		if (upper.end() == next)
		{
			return std::nullopt;
		}

		PanelRevision revision;
		revision.Letter = *next++;
		for (; (upper.end() != next) && (revision.Letter == *next); ++next)
		{
			++revision.Repeats;
		}

		// "Yg" is a revision, but a word such as "OneTouch" or "Spa Switch" is not.
		constexpr std::ptrdiff_t MAX_LETTERS_AFTER_REVISION{ 1 };
		if (std::distance(next, std::find_if_not(next, upper.end(), IsLetter)) > MAX_LETTERS_AFTER_REVISION)
		{
			return std::nullopt;
		}

		while (upper.end() != next)
		{
			if (IsDigit(*next))
			{
				constexpr std::uint32_t MAX_NUMBER{ 100000 };
				std::uint32_t number{ 0 };
				for (; (upper.end() != next) && IsDigit(*next); ++next)
				{
					number = std::min(MAX_NUMBER, (number * 10) + static_cast<std::uint32_t>(*next - '0'));
				}
				revision.Numbers.push_back(number);
			}
			else
			{
				if (IsLetter(*next))
				{
					revision.Suffix.push_back(*next);
				}
				++next;
			}
		}

		return revision;
	}

	std::string_view MinimumRevision(PanelFeature feature)
	{
		const auto* rule = FindRule(feature);
		return (nullptr != rule) ? rule->minimum_revision : std::string_view{};
	}

	FeatureProof ProofOf(PanelFeature feature)
	{
		const auto* rule = FindRule(feature);
		return (nullptr != rule) ? rule->proof : FeatureProof{};
	}

	FeatureSupport SupportFor(PanelFeature feature, std::string_view panel_revision)
	{
		const auto revision = ParsePanelRevision(panel_revision);
		const auto minimum = ParsePanelRevision(MinimumRevision(feature));
		if (!revision.has_value() || !minimum.has_value())
		{
			return FeatureSupport::RevisionUnknown;
		}

		return (revision.value() >= minimum.value()) ? FeatureSupport::Supported : FeatureSupport::TooOld;
	}

	bool IsFeatureUsable(PanelFeature feature, std::string_view panel_revision)
	{
		switch (SupportFor(feature, panel_revision))
		{
		case FeatureSupport::Supported:
			return true;

		case FeatureSupport::RevisionUnknown:
		{
			const auto* rule = FindRule(feature);
			return (nullptr != rule) && rule->usable_when_revision_unknown;
		}

		case FeatureSupport::TooOld:
		default:
			return false;
		}
	}

	std::span<const SelectableFeature> SelectableFeatures()
	{
		return SELECTABLE_FEATURES;
	}

	bool DisturbsRealIAqualink(PanelFeature feature, std::string_view panel_revision)
	{
		using enum PanelFeature;

		if (FastTouchPanel == feature)
		{
			// The pages stayed with the real one in two tests of the fast touch panel alone.
			const auto revision = ParsePanelRevision(panel_revision);
			const auto proved = ParsePanelRevision(ProofOf(feature).revision);
			return !revision.has_value() || !proved.has_value() || (revision.value() < proved.value());
		}

		return std::ranges::contains(std::array{ DirectSetpoints, DirectSwitching, ChangeNotices, DirectLights }, feature);
	}

	bool IsFeatureOn(Kernel::FeatureSwitch selected, PanelFeature feature, std::string_view panel_revision, bool has_real_iaqualink)
	{
		switch (selected)
		{
		case Kernel::FeatureSwitch::Auto:
			return IsFeatureUsable(feature, panel_revision) && !(has_real_iaqualink && DisturbsRealIAqualink(feature, panel_revision));

		case Kernel::FeatureSwitch::On:
			return true;

		case Kernel::FeatureSwitch::Off:
		default:
			return false;
		}
	}

}
// namespace AqualinkAutomate::Jandy::Startup
