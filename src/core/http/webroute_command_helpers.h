#pragma once

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/responses/response_405.h"
#include "http/server/server_fields.h"
#include "http/server/server_types.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/command_tracker.h"

// Shared helpers for the equipment command web routes (heater, circulation, ...). These collapse
// the boilerplate every command route repeats (result->status mapping, the no-dispatcher guard,
// and JSON-object body parsing) into one place so each route only carries its own field handling.
namespace AqualinkAutomate::HTTP
{
	// Map a command-dispatch result to the HTTP status a route should return.
	constexpr HTTP::Status StatusForCommandResult(Interfaces::ICommandDispatcher::CommandResult result)
	{
		using enum Interfaces::ICommandDispatcher::CommandResult;
		using enum HTTP::Status;
		switch (result)
		{
		case Success:              return ok;
		case InvalidValue:         return bad_request;
		case DeviceNotFound:
		case NoSerialAdapter:      return service_unavailable;
		case AmbiguousName:
		case UnknownEquipmentType: return unprocessable_entity;
		// A capable controller exists but is still applying an earlier command on the same
		// shared channel -- transient, unlike the 503 cases above, so a caller should retry
		// shortly rather than treat this as the equipment/link being unavailable.
		case Busy:                 return conflict;
		default:                   return internal_server_error;
		}
	}

	// When `result` is Busy, adds a top-level `error`/`code` pair to `body` explaining that a
	// capable controller is still applying an earlier command -- so a caller reading a 409 gets
	// an actionable reason instead of just the bare per-field "error" status. `code` should name
	// a matching `error.<code>` i18n catalog key (docs/i18n.md) so the web UI can translate it;
	// `message` is the English fallback the server sends verbatim when no such key exists (or for
	// non-web callers). No-op for every other result.
	inline void NoteBusyReason(nlohmann::json& body, Interfaces::ICommandDispatcher::CommandResult result,
		std::string_view code, std::string_view message)
	{
		if (Interfaces::ICommandDispatcher::CommandResult::Busy == result)
		{
			body["error"] = message;
			body["code"] = code;
		}
	}

	// When `result` is Success, adds the `command_id` that a client uses to follow the accepted
	// command (GET /api/equipment/commands/{id}, and the CommandOutcome WebSocket event). Call it
	// straight after the dispatch and before the next one: it reads the most recently tracked command.
	inline void NoteCommandId(nlohmann::json& body, Interfaces::ICommandDispatcher::CommandResult result,
		const std::shared_ptr<Kernel::CommandTracker>& tracker)
	{
		if ((Interfaces::ICommandDispatcher::CommandResult::Success == result) && (nullptr != tracker))
		{
			body["command_id"] = tracker->LastCommandId();
		}
	}

	// The `reason` of an answer when two or more auxiliaries have the given name.
	inline constexpr std::string_view REASON_AMBIGUOUS_NAME{ "ambiguous_name" };

	inline void NoteAmbiguousName(nlohmann::json& body, Interfaces::ICommandDispatcher::CommandResult result)
	{
		if (Interfaces::ICommandDispatcher::CommandResult::AmbiguousName == result)
		{
			body["reason"] = REASON_AMBIGUOUS_NAME;
		}
	}

	// Returns a 503 response when no command dispatcher is wired, else std::nullopt.
	inline std::optional<HTTP::Response> RequireCommandDispatcher(const HTTP::Request& req,
		const std::shared_ptr<Interfaces::ICommandDispatcher>& dispatcher)
	{
		if (!dispatcher)
		{
			return MakeResponse(req, HTTP::Status::service_unavailable, ContentTypes::TEXT_PLAIN, "Command dispatcher not available");
		}
		return std::nullopt;
	}

	// Parse the request body as a JSON object into `out`; returns a 400 response on failure.
	inline std::optional<HTTP::Response> ParseJsonObjectBody(const HTTP::Request& req, nlohmann::json& out)
	{
		out = nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false);
		if (out.is_discarded() || !out.is_object())
		{
			return MakeResponse(req, HTTP::Status::bad_request, ContentTypes::TEXT_PLAIN, "request body must be a JSON object");
		}
		return std::nullopt;
	}

	// Drive a POST-only JSON-command route end-to-end: 405 for non-POST, 503 when no command
	// dispatcher is wired, 400 for a non-object body; otherwise invoke `handle(payload)` with the
	// parsed JSON object and return its response. Each route supplies only its own field handling.
	template<typename Handler>
	HTTP::Response HandleJsonCommandRoute(const HTTP::Request& req,
		const std::shared_ptr<Interfaces::ICommandDispatcher>& dispatcher, Handler&& handle)
	{
		if (req.method() != HTTP::Verbs::post)
		{
			return HTTP::Responses::Response_405(req);
		}

		if (auto err = RequireCommandDispatcher(req, dispatcher); err.has_value())
		{
			return std::move(*err);
		}

		nlohmann::json payload;
		if (auto err = ParseJsonObjectBody(req, payload); err.has_value())
		{
			return std::move(*err);
		}

		return handle(payload);
	}
}
// namespace AqualinkAutomate::HTTP
