#include <source_location>
#include <utility>

#include <nlohmann/json.hpp>

#include "alerting/webhook_sink.h"
#include "http/server/make_response.h"
#include "http/server/responses/response_405.h"
#include "http/server/responses/response_503.h"
#include "http/webroute_alerts_webhook.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{

	WebRoute_AlertsWebhook::WebRoute_AlertsWebhook(std::shared_ptr<Alerting::WebhookSink> webhook_sink) :
		m_WebhookSink(std::move(webhook_sink))
	{
	}

	HTTP::Response WebRoute_AlertsWebhook::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_AlertsWebhook::OnRequest", std::source_location::current());

		if (!m_WebhookSink)
		{
			return HTTP::Responses::Response_503(req);
		}

		switch (req.method())
		{
		case HTTP::Verbs::get:
		{
			nlohmann::json last = nullptr;
			if (const auto delivery = m_WebhookSink->LastDelivery(); delivery.has_value())
			{
				last = {
					{ "ts", delivery->ts },
					{ "ok", delivery->ok },
					{ "http_status", (0 != delivery->http_status) ? nlohmann::json(delivery->http_status) : nlohmann::json(nullptr) },
					{ "error", !delivery->error.empty() ? nlohmann::json(delivery->error) : nlohmann::json(nullptr) },
				};
			}

			const nlohmann::json body = {
				{ "pending", m_WebhookSink->IsPending() },
				{ "last_delivery", std::move(last) },
			};
			return MakeJsonResponse(req, HTTP::Status::ok, body.dump());
		}

		case HTTP::Verbs::post:
			if (!m_WebhookSink->PostTest())
			{
				return MakeErrorResponse(req, HTTP::Status::conflict, "webhook_not_configured", "No alert webhook URL is configured");
			}
			return MakeJsonResponse(req, HTTP::Status::accepted, R"({"status":"queued"})");

		default:
			return HTTP::Responses::Response_405(req);
		}
	}

}
// namespace AqualinkAutomate::HTTP
