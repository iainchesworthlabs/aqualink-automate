#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/entitlement_vocabulary.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::Alerting
{
	class WebhookSink;
}

namespace AqualinkAutomate::HTTP
{
	inline constexpr char ALERTS_WEBHOOK_ROUTE_URL[] = "/api/alerts/webhook";

	// Alert webhook test and status.
	//   POST /api/alerts/webhook   -> send a test notification (202), 409 with no URL set
	//   GET  /api/alerts/webhook   -> the result of the latest delivery
	// The request to the webhook server is asynchronous, so a client sends the test and
	// then reads the status until `pending` is false.
	class WebRoute_AlertsWebhook : public Interfaces::IWebRoute<ALERTS_WEBHOOK_ROUTE_URL>
	{
	public:
		explicit WebRoute_AlertsWebhook(std::shared_ptr<Alerting::WebhookSink> webhook_sink);
		~WebRoute_AlertsWebhook() override = default;

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		// The same entitlement as changing the webhook in the preferences.
		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}

	private:
		std::shared_ptr<Alerting::WebhookSink> m_WebhookSink;
	};

}
// namespace AqualinkAutomate::HTTP
