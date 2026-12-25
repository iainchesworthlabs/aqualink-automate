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
		};

		// See docs/aqualink_rs_revisions.md for the sources.
		constexpr std::array FEATURE_RULES
		{
			FeatureRule{ PanelFeature::RsKeypad,             "C", true },
			FeatureRule{ PanelFeature::SpaLinkRemote,        "G", true },
			FeatureRule{ PanelFeature::SerialAdapter,        "I", true },
			FeatureRule{ PanelFeature::SerialAdapterLights,  "I", true },
			FeatureRule{ PanelFeature::OneTouch,             "I", true },
			FeatureRule{ PanelFeature::CpuBoard,             "N", false },
			FeatureRule{ PanelFeature::VariableSpeedPumps,   "O", false },
			FeatureRule{ PanelFeature::ChemlinkChlorinators, "P", false },
			FeatureRule{ PanelFeature::AqualinkTouch,        "Q", true },
			FeatureRule{ PanelFeature::FastTouchPanel,       "Q", false },
			// Known to work on T.2, and not tested on T. It has its own setting, and the app uses a
			// different route if the panel does not do the command.
			FeatureRule{ PanelFeature::DirectSetpoints,      "T", false },
			// Both work on the T.0.1 controller of the training emulator, and are not tested on a panel.
			FeatureRule{ PanelFeature::DirectSwitching,      "T", false },
			FeatureRule{ PanelFeature::ChangeNotices,        "T", false },
			FeatureRule{ PanelFeature::IAqualinkCloud,       "R", false },
			FeatureRule{ PanelFeature::AddressedPumps,       "W", false },
			FeatureRule{ PanelFeature::InfiniteWatercolors,  "Y", false }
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

}
// namespace AqualinkAutomate::Jandy::Startup
