#include <chrono>
#include <optional>
#include <string>

#include <magic_enum/magic_enum.hpp>

#include "http/json/json_command_tracker.h"

namespace AqualinkAutomate::Kernel
{
	namespace
	{
		nlohmann::json EpochSecondsOrNull(const std::optional<std::chrono::system_clock::time_point>& when)
		{
			if (!when.has_value())
			{
				return nullptr;
			}

			return std::chrono::duration_cast<std::chrono::seconds>(when->time_since_epoch()).count();
		}
	}
	// unnamed namespace

	void to_json(nlohmann::json& j, const TrackedCommand& command)
	{
		j = nlohmann::json{
			{ "command_id", command.id },
			{ "description", command.description },
			{ "state", std::string{ magic_enum::enum_name(command.state) } },
			{ "detail", command.detail },
			{ "queued_at", EpochSecondsOrNull(command.queued_at) },
			{ "sent_at", EpochSecondsOrNull(command.sent_at) },
			{ "finished_at", EpochSecondsOrNull(command.finished_at) }
		};
	}

}
// namespace AqualinkAutomate::Kernel
