#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string_view>

#include "auth/proxy_identity.h"

namespace AqualinkAutomate::Auth
{

	namespace
	{
		constexpr std::size_t MAX_IDENTITY_LENGTH{ 256 };

		std::string_view Trim(std::string_view text)
		{
			while (!text.empty() && ((' ' == text.front()) || ('\t' == text.front()))) { text.remove_prefix(1); }
			while (!text.empty() && ((' ' == text.back()) || ('\t' == text.back()))) { text.remove_suffix(1); }
			return text;
		}

		struct HeaderLookup
		{
			std::string_view Value{};
			bool Duplicated{ false };
		};

		HeaderLookup FindSingleHeader(const HTTP::Request& req, const std::string& name)
		{
			const auto [first, last] = req.equal_range(name);

			if (first == last)
			{
				return {};
			}

			const auto value = first->value();

			return { .Value = Trim({ value.data(), value.size() }), .Duplicated = (std::next(first) != last) };
		}

		bool IsUsableIdentity(const HeaderLookup& header)
		{
			return !header.Duplicated && !header.Value.empty() && (header.Value.size() <= MAX_IDENTITY_LENGTH);
		}

		void AddUnique(std::vector<std::string>& groups, const std::string& group)
		{
			if (!std::ranges::contains(groups, group))
			{
				groups.push_back(group);
			}
		}
	}
	// anonymous namespace

	std::optional<ExternalProfile> ReadProxyIdentity(const HTTP::Request& req, const ProxyIdentityConfig& config)
	{
		const auto user = FindSingleHeader(req, config.UserHeader);
		const auto id = config.IdHeader.empty() ? user : FindSingleHeader(req, config.IdHeader);
		const auto groups = config.GroupsHeader.empty() ? HeaderLookup{} : FindSingleHeader(req, config.GroupsHeader);

		if (!IsUsableIdentity(user) || !IsUsableIdentity(id) || groups.Duplicated)
		{
			return std::nullopt;
		}

		ExternalProfile profile;
		profile.Identity.Provider = SubjectProvider::Proxy;
		profile.Identity.Subject = std::string{ id.Value };
		profile.Username = std::string{ user.Value };

		if (!config.DefaultGroup.empty())
		{
			AddUnique(profile.Groups, config.DefaultGroup);
		}

		std::string_view remaining = groups.Value;

		while (!remaining.empty())
		{
			const auto separator = remaining.find(config.GroupSeparator);
			const auto provider_group = Trim(remaining.substr(0, separator));

			for (const auto& [from, to] : config.GroupMap)
			{
				if (from == provider_group)
				{
					AddUnique(profile.Groups, to);
				}
			}

			remaining = (std::string_view::npos == separator) ? std::string_view{} : remaining.substr(separator + 1);
		}

		return profile;
	}

}
// namespace AqualinkAutomate::Auth
