#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <boost/asio/io_context.hpp>

#include "alerting/alert_condition.h"
#include "alerting/webhook_config.h"

namespace AqualinkAutomate::Alerting
{

	//=========================================================================
	// WebhookSink — best-effort async HTTP/HTTPS POST of alert transitions.
	//
	// Each transition is sent to the configured URL in one of two formats:
	//   Json  {"condition": "...", "state": "raised"|"cleared", "ts": <unix>, "detail": "..."}
	//   Ntfy  the detail as text, with Title, Priority and Tags headers
	// The configuration is read FRESH on every transition so that it can be changed at
	// runtime via the preferences API (an empty/invalid URL is simply a no-op).  Runs
	// entirely on the application io_context (no extra threads, no blocking waits),
	// retries once on a transport failure, then logs and drops: an unreachable webhook
	// must NEVER wedge the main loop.
	//=========================================================================
	class WebhookSink
	{
	public:
		using ConfigProvider = std::function<WebhookConfig()>;

		// The result of the latest delivery that has finished.
		struct Delivery
		{
			std::int64_t ts{ 0 };          // unix seconds (UTC)
			bool ok{ false };              // the server answered 2xx
			unsigned int http_status{ 0 }; // 0 when the server did not answer
			std::string error;             // why the server could not be reached
		};

		WebhookSink(boost::asio::io_context& io_context, ConfigProvider config_provider);

		// Fire-and-forget POST for one transition (returns immediately). No-op
		// when the current URL is empty or not a valid http/https URL.
		void Post(const AlertTransition& transition);

		// Send a test notification with the current configuration. Returns false when no
		// valid URL is configured.
		bool PostTest();

		// True while a request is in progress.
		bool IsPending() const;

		std::optional<Delivery> LastDelivery() const;

		// Build the JSON request body for a transition (pure; unit-tested).
		static std::string BuildPayload(const AlertTransition& transition);

	private:
		// Shared with the requests in progress, which can outlive the sink.
		struct DeliveryState
		{
			unsigned int pending{ 0 };
			std::optional<Delivery> last;
		};

		bool Send(const AlertTransition& transition);

		boost::asio::io_context& m_IoContext;
		ConfigProvider m_ConfigProvider;
		std::shared_ptr<DeliveryState> m_Deliveries;
	};

}
// namespace AqualinkAutomate::Alerting
