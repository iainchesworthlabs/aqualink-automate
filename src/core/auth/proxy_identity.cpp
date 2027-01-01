#include <cstddef>
#include <iterator>
#include <string_view>
#include <vector>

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

		// An empty name is a header that is not configured, so it gives an empty result.
		HeaderLookup FindSingleHeader(const HTTP::Request& req, const std::string& name)
		{
			if (name.empty())
			{
				return {};
			}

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
	}
	// anonymous namespace

	std::optional<ExternalProfile> ReadProxyIdentity(const HTTP::Request& req, const ProxyIdentityConfig& config)
	{
		const auto user = FindSingleHeader(req, config.UserHeader);
		const auto id = config.IdHeader.empty() ? user : FindSingleHeader(req, config.IdHeader);
		const auto groups = FindSingleHeader(req, config.GroupsHeader);

		if (!IsUsableIdentity(user) || !IsUsableIdentity(id) || groups.Duplicated)
		{
			return std::nullopt;
		}

		ExternalProfile profile;
		profile.Identity.Provider = SubjectProvider::Proxy;
		profile.Identity.Subject = std::string{ id.Value };
		profile.Username = std::string{ user.Value };

		std::vector<std::string_view> provider_groups;
		std::string_view remaining = groups.Value;

		while (!remaining.empty())
		{
			const auto separator = remaining.find(config.GroupSeparator);
			provider_groups.push_back(Trim(remaining.substr(0, separator)));
			remaining = (std::string_view::npos == separator) ? std::string_view{} : remaining.substr(separator + 1);
		}

		profile.Groups = config.Groups.Apply(provider_groups);

		return profile;
	}

}
// namespace AqualinkAutomate::Auth
