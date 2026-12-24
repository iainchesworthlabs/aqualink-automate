#include <algorithm>
#include <cstddef>

#include <boost/url/parse.hpp>
#include <boost/url/scheme.hpp>
#include <boost/url/url_view.hpp>

#include "alerting/webhook_config.h"

namespace AqualinkAutomate::Alerting
{
	namespace
	{
		constexpr std::size_t MAX_AUTHORIZATION_LENGTH{ 4096 };
		constexpr std::string_view FORMAT_JSON{ "json" };
		constexpr std::string_view FORMAT_NTFY{ "ntfy" };
	}
	// unnamed namespace

	std::string_view WebhookFormatName(WebhookFormat format)
	{
		return (WebhookFormat::Ntfy == format) ? FORMAT_NTFY : FORMAT_JSON;
	}

	std::optional<WebhookFormat> WebhookFormatFromName(std::string_view name)
	{
		if (FORMAT_JSON == name) { return WebhookFormat::Json; }
		if (FORMAT_NTFY == name) { return WebhookFormat::Ntfy; }
		return std::nullopt;
	}

	bool IsValidWebhookUrl(const std::string& url)
	{
		const auto parsed = boost::urls::parse_uri(url);
		if (!parsed)
		{
			return false;
		}
		const auto scheme = parsed->scheme();
		return (scheme == "http" || scheme == "https") && parsed->has_authority();
	}

	bool IsValidWebhookAuthorization(std::string_view authorization)
	{
		return (authorization.size() <= MAX_AUTHORIZATION_LENGTH)
			&& std::ranges::all_of(authorization, [](char c) { return c >= ' ' && c <= '~'; });
	}

	bool IsSameWebhookServer(const std::string& lhs, const std::string& rhs)
	{
		const auto left = boost::urls::parse_uri(lhs);
		const auto right = boost::urls::parse_uri(rhs);
		if (!left || !right)
		{
			return false;
		}

		const auto port_of = [](const boost::urls::url_view& url)
			{
				return url.has_port() ? url.port_number() : boost::urls::default_port(url.scheme_id());
			};

		return (left->scheme_id() == right->scheme_id())
			&& (left->host() == right->host())
			&& (port_of(*left) == port_of(*right));
	}

}
// namespace AqualinkAutomate::Alerting
