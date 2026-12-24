#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace AqualinkAutomate::Alerting
{

	// How an alert is written to the webhook.
	enum class WebhookFormat
	{
		Json,   // the transition as a JSON document, for automations
		Ntfy    // a phone notification, published to an ntfy topic
	};

	inline constexpr std::uint32_t WEBHOOK_REPEAT_HOURS_DEFAULT{ 24 };
	inline constexpr std::uint32_t WEBHOOK_REPEAT_HOURS_MAX{ 720 };

	struct WebhookConfig
	{
		std::string url;
		WebhookFormat format{ WebhookFormat::Json };
		std::string authorization;   // whole Authorization header value; empty sends no header
	};

	// The names used in the options, the preferences file and the API.
	std::string_view WebhookFormatName(WebhookFormat format);
	std::optional<WebhookFormat> WebhookFormatFromName(std::string_view name);

	// An absolute http or https URL with a host.
	bool IsValidWebhookUrl(const std::string& url);

	// Printable ASCII only. A line break in the value would let it add headers.
	bool IsValidWebhookAuthorization(std::string_view authorization);

	// True when both URLs have the same scheme, host and port.
	bool IsSameWebhookServer(const std::string& lhs, const std::string& rhs);

}
// namespace AqualinkAutomate::Alerting
