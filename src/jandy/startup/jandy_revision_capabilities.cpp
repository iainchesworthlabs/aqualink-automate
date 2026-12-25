#include "startup/jandy_revision_capabilities.h"

#include <string>

#include "startup/jandy_panel_features.h"

namespace AqualinkAutomate::Jandy::Startup
{

	std::optional<char> ParseRevisionLetter(const std::string& revision)
	{
		const auto parsed = ParsePanelRevision(revision);
		return parsed.has_value() ? std::optional<char>{ parsed->Letter } : std::nullopt;
	}

	RevisionCapabilities DeriveRevisionCapabilities(const std::string& revision)
	{
		RevisionCapabilities caps;

		auto letter = ParseRevisionLetter(revision);
		if (!letter.has_value())
		{
			return caps;  // is_known == false; all capabilities false
		}

		caps.revision_letter = letter.value();
		caps.is_known = true;

		const auto has = [&revision](PanelFeature feature) { return FeatureSupport::Supported == SupportFor(feature, revision); };

		using enum PanelFeature;
		caps.serial_adapter_support = has(SerialAdapter);
		caps.onetouch_support = has(OneTouch);
		caps.cpu_board = has(CpuBoard);
		caps.variable_speed_pumps = has(VariableSpeedPumps);
		caps.chemlink_chlorinators = has(ChemlinkChlorinators);
		caps.aqualink_touch = has(AqualinkTouch);
		caps.iaqualink_cloud = has(IAqualinkCloud);
		caps.addressed_vs_pumps = has(AddressedPumps);
		caps.infinite_watercolors = has(InfiniteWatercolors);

		return caps;
	}

}
// namespace AqualinkAutomate::Jandy::Startup
