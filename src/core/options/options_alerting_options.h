#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <vector>

#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>

#include "alerting/webhook_config.h"
#include "errors/options_errors.h"
#include "options/options_option_type.h"

namespace AqualinkAutomate::Options::Alerting
{

	/// Fault-detection / alerting settings (WS3).
	struct tagAlertingSettings
	{
		static const std::string& AreaName()
		{
			static const std::string AREA_NAME{ "Alerting" };
			return AREA_NAME;
		}

		/// Salt PPM below which the salt_low condition raises.  0 disables the
		/// salt check entirely.  Clears with +100 ppm hysteresis.
		std::uint32_t salt_low_ppm{ 2600 };

		/// Optional webhook URL (http/https).  Empty => no webhook is sent; only
		/// the MQTT problem entities and UI toasts are produced.
		std::string webhook_url;

		/// How the alert is written to the webhook: JSON, or an ntfy notification.
		AqualinkAutomate::Alerting::WebhookFormat webhook_format{ AqualinkAutomate::Alerting::WebhookFormat::Json };

		/// Optional Authorization header value sent to the webhook.  Secret.
		std::string webhook_authorization;

		/// Hours between reminders while an alert stays raised.  0 disables them.
		std::uint32_t webhook_repeat_hours{ AqualinkAutomate::Alerting::WEBHOOK_REPEAT_HOURS_DEFAULT };

		/// Seconds with no decoded protocol message before serial_comms_loss
		/// raises.  Must be > 0.
		std::uint32_t comms_timeout_seconds{ 60 };
	};

	using AlertingSettings = tagAlertingSettings;

	class OptionsProcessor
	{
	private:
		AppOptionPtr OPTION_SALT_LOW_PPM{ make_appoption("alert-salt-low-ppm", "Salt PPM threshold for the salt-low alert (0 disables)", boost::program_options::value<std::uint32_t>()->default_value(2600)) };
		AppOptionPtr OPTION_WEBHOOK_URL{ make_appoption("alert-webhook-url", "Webhook URL (http/https). The app sends a POST request to it each time an alert changes", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_WEBHOOK_FORMAT{ make_appoption("alert-webhook-format", "Format of the webhook request: json, or ntfy for a phone notification", boost::program_options::value<std::string>()->default_value("json")) };
		AppOptionPtr OPTION_WEBHOOK_AUTHORIZATION{ make_appoption("alert-webhook-authorization", "Value of the Authorization header for the webhook (example: 'Bearer <token>')", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_WEBHOOK_REPEAT_HOURS{ make_appoption("alert-webhook-repeat-hours", "Hours between webhook reminders while an alert stays active (0 disables)", boost::program_options::value<std::uint32_t>()->default_value(AqualinkAutomate::Alerting::WEBHOOK_REPEAT_HOURS_DEFAULT)) };
		AppOptionPtr OPTION_COMMS_TIMEOUT{ make_appoption("alert-comms-timeout-seconds", "Seconds without a decoded message before the app raises the serial-comms-loss alert", boost::program_options::value<std::uint32_t>()->default_value(60)) };

		const std::vector<AppOptionPtr> AlertingOptionsCollection
		{
			OPTION_SALT_LOW_PPM,
			OPTION_WEBHOOK_URL,
			OPTION_WEBHOOK_FORMAT,
			OPTION_WEBHOOK_AUTHORIZATION,
			OPTION_WEBHOOK_REPEAT_HOURS,
			OPTION_COMMS_TIMEOUT
		};

	public:
		using SettingsType = AlertingSettings;

	public:
		std::string Name() const { return SettingsType::AreaName(); }
		boost::program_options::options_description Options() const;

		void Validate(const boost::program_options::variables_map& vm) const;
		std::expected<SettingsType, ErrorCodes::Options_ErrorCodes> Process(boost::program_options::variables_map& vm) const;
	};

}
// namespace AqualinkAutomate::Options::Alerting
