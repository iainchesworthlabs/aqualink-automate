#include "startup/jandy_panel_features.h"
#include "utility/panel_model.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <utility>

namespace AqualinkAutomate::Utility
{

	namespace
	{
		constexpr std::array<std::pair<uint16_t, std::string_view>, 15> PANEL_MODELS
		{ {
			{ 6520, "RS-8 Combo" },
			{ 6521, "RS-6 Combo" },
			{ 6522, "RS-4 Combo" },
			{ 6523, "RS-8 Only" },
			{ 6524, "RS-6 Only" },
			{ 6525, "RS-4 Only" },
			{ 6526, "RS-2/6 Dual" },
			{ 6536, "PD-8 Combo" },
			{ 6537, "PD-8 Only" },
			{ 7201, "RS-12 Combo" },
			{ 7202, "RS-16 Combo" },
			{ 7214, "RS-12 Only" },
			{ 7215, "RS-16 Only" },
			{ 7216, "RS-2/10 Dual" },
			{ 7217, "RS-2/14 Dual" },
		} };

		// The message layer changes each byte that is not printable, such as the tab after the
		// label, into '?'.
		constexpr std::string_view SEPARATORS{ " \t?" };

		std::string_view TrimSeparators(std::string_view text)
		{
			const std::size_t first = text.find_first_not_of(SEPARATORS);
			if (std::string_view::npos == first)
			{
				return {};
			}

			return text.substr(first, text.find_last_not_of(SEPARATORS) - first + 1);
		}
	}
	// unnamed namespace

	std::optional<std::string_view> PanelTypeFromModelNumber(uint16_t model_number)
	{
		const auto it = std::ranges::find(PANEL_MODELS, model_number, &std::pair<uint16_t, std::string_view>::first);
		return (it != PANEL_MODELS.end()) ? std::optional{ it->second } : std::nullopt;
	}

	bool IsPanelType(std::string_view text)
	{
		static constexpr std::array<std::string_view, 2> FAMILIES{ "RS-", "PD-" };
		return std::ranges::any_of(FAMILIES, [text](std::string_view family)
			{
				return text.starts_with(family)
					&& (family.size() < text.size())
					&& (0 != std::isdigit(static_cast<unsigned char>(text[family.size()])));
			});
	}

	bool NotePanelDetail(Kernel::EquipmentVersions& versions, const std::string& row)
	{
		const std::size_t colon = row.find(':');
		if (std::string::npos == colon)
		{
			return false;
		}

		const std::string_view text{ row };
		const std::string_view label = TrimSeparators(text.substr(0, colon));
		const std::string value{ TrimSeparators(text.substr(colon + 1)) };
		if (value.empty())
		{
			return false;
		}

		if ("Model" == label)
		{
			if (!IsPanelType(value))
			{
				return false;
			}

			versions.Set("Type", value);
			return true;
		}

		if ("CPU p/n" == label)
		{
			versions.Set("Model", value);
			return true;
		}

		if ("AquaLink" == label)
		{
			if (!Jandy::Startup::ParsePanelRevision(value).has_value())
			{
				return false;
			}

			if (!versions.Get("Revision").starts_with(value))
			{
				versions.Set("Revision", value);
			}
			return true;
		}

		return false;
	}

}
// namespace AqualinkAutomate::Utility
