#include <algorithm>

#include "auth/external_profile.h"

namespace AqualinkAutomate::Auth
{

	std::vector<std::string> GroupMapping::Apply(const std::vector<std::string_view>& provider_groups) const
	{
		std::vector<std::string> groups;

		const auto add = [&groups](const std::string& group)
		{
			if (!std::ranges::contains(groups, group))
			{
				groups.push_back(group);
			}
		};

		if (!DefaultGroup.empty())
		{
			add(DefaultGroup);
		}

		for (const auto provider_group : provider_groups)
		{
			for (const auto& [from, to] : Map)
			{
				if (from == provider_group)
				{
					add(to);
				}
			}
		}

		return groups;
	}

}
// namespace AqualinkAutomate::Auth
