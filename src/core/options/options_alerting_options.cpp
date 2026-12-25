#include <format>
#include <string>

#include <boost/program_options/value_semantic.hpp>

#include "exceptions/exception_optionparsingfailed.h"
#include "logging/logging.h"
#include "options/options_alerting_options.h"
#include "utility/get_terminal_column_width.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Options::Alerting
{

	namespace
	{
		constexpr std::uint32_t SALT_LOW_PPM_MAX{ 6000 };
	}
	// unnamed namespace

	boost::program_options::options_description OptionsProcessor::Options() const
	{
		boost::program_options::options_description options(SettingsType::AreaName(), Utility::get_terminal_column_width());

		LogDebug(Channel::Options, std::format("Adding {} options from the {} set", AlertingOptionsCollection.size(), SettingsType::AreaName()));
		for (auto& option : AlertingOptionsCollection)
		{
			options.add((*option)());
		}

		return options;
	}

	void OptionsProcessor::Validate(const boost::program_options::variables_map& vm) const
	{
		// AppOption::IsPresent/As take a non-const variables_map (operator[] is
		// non-const); Validate receives a const ref, so read through a local copy.
		boost::program_options::variables_map vm_local = vm;

		if (OPTION_SALT_LOW_PPM->IsPresent(vm_local))
		{
			const auto ppm = OPTION_SALT_LOW_PPM->As<std::uint32_t>(vm_local);
			if (ppm > SALT_LOW_PPM_MAX)
			{
				throw Exceptions::OptionParsingFailed(std::format("alert-salt-low-ppm must be between 0 and {} (got {})", SALT_LOW_PPM_MAX, ppm));
			}
		}

		if (OPTION_COMMS_TIMEOUT->IsPresent(vm_local))
		{
			const auto secs = OPTION_COMMS_TIMEOUT->As<std::uint32_t>(vm_local);
			if (secs == 0)
			{
				throw Exceptions::OptionParsingFailed("alert-comms-timeout-seconds must be greater than 0");
			}
		}

		if (OPTION_WEBHOOK_URL->IsPresent(vm_local))
		{
			const auto url = OPTION_WEBHOOK_URL->As<std::string>(vm_local);
			if (!AqualinkAutomate::Alerting::IsValidWebhookUrl(url))
			{
				throw Exceptions::OptionParsingFailed("alert-webhook-url must be an absolute http:// or https:// URL");
			}
		}

		if (OPTION_WEBHOOK_FORMAT->IsPresent(vm_local))
		{
			const auto format = OPTION_WEBHOOK_FORMAT->As<std::string>(vm_local);
			if (!AqualinkAutomate::Alerting::WebhookFormatFromName(format).has_value())
			{
				throw Exceptions::OptionParsingFailed(std::format("alert-webhook-format must be 'json' or 'ntfy' (got '{}')", format));
			}
		}

		if (OPTION_WEBHOOK_AUTHORIZATION->IsPresent(vm_local))
		{
			// The value is a secret, so it must not appear in the message.
			if (!AqualinkAutomate::Alerting::IsValidWebhookAuthorization(OPTION_WEBHOOK_AUTHORIZATION->As<std::string>(vm_local)))
			{
				throw Exceptions::OptionParsingFailed("alert-webhook-authorization must contain printable ASCII characters only");
			}
		}

		if (OPTION_WEBHOOK_REPEAT_HOURS->IsPresent(vm_local))
		{
			const auto hours = OPTION_WEBHOOK_REPEAT_HOURS->As<std::uint32_t>(vm_local);
			if (hours > AqualinkAutomate::Alerting::WEBHOOK_REPEAT_HOURS_MAX)
			{
				throw Exceptions::OptionParsingFailed(std::format("alert-webhook-repeat-hours must be between 0 and {} (got {})", AqualinkAutomate::Alerting::WEBHOOK_REPEAT_HOURS_MAX, hours));
			}
		}
	}

	std::expected<OptionsProcessor::SettingsType, ErrorCodes::Options_ErrorCodes> OptionsProcessor::Process(boost::program_options::variables_map& vm) const
	{
		SettingsType settings;

		if (OPTION_SALT_LOW_PPM->IsPresent(vm))
		{
			settings.salt_low_ppm = OPTION_SALT_LOW_PPM->As<std::uint32_t>(vm);
		}

		if (OPTION_WEBHOOK_URL->IsPresent(vm))
		{
			settings.webhook_url = OPTION_WEBHOOK_URL->As<std::string>(vm);
		}

		if (OPTION_WEBHOOK_FORMAT->IsPresent(vm))
		{
			settings.webhook_format = AqualinkAutomate::Alerting::WebhookFormatFromName(OPTION_WEBHOOK_FORMAT->As<std::string>(vm)).value_or(settings.webhook_format);
		}

		if (OPTION_WEBHOOK_AUTHORIZATION->IsPresent(vm))
		{
			settings.webhook_authorization = OPTION_WEBHOOK_AUTHORIZATION->As<std::string>(vm);
		}

		if (OPTION_WEBHOOK_REPEAT_HOURS->IsPresent(vm))
		{
			settings.webhook_repeat_hours = OPTION_WEBHOOK_REPEAT_HOURS->As<std::uint32_t>(vm);
		}

		if (OPTION_COMMS_TIMEOUT->IsPresent(vm))
		{
			settings.comms_timeout_seconds = OPTION_COMMS_TIMEOUT->As<std::uint32_t>(vm);
		}

		return settings;
	}

}
// namespace AqualinkAutomate::Options::Alerting
