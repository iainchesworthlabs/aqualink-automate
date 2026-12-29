#include <format>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/routing/routing.h"
#include "http/webroute_admin_helpers.h"
#include "http/webroute_pairing.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		HTTP::Response MethodNotAllowed(const HTTP::Request& req, std::string_view allowed)
		{
			return MakeErrorResponse(req, HTTP::Status::method_not_allowed, "method_not_allowed", std::format("Method not allowed. Use {}.", allowed), { { "allowed", std::string{ allowed } } });
		}

		HTTP::Response UnknownRequest(const HTTP::Request& req)
		{
			return MakeErrorResponse(req, HTTP::Status::not_found, "pairing_not_found", "No panel waits with this request. It can be too old.");
		}

		std::string TextField(const nlohmann::json& body, const char* name)
		{
			const auto it = body.is_object() ? body.find(name) : body.end();
			return ((body.end() != it) && it->is_string()) ? it->get<std::string>() : std::string{};
		}

		// A panel on a wall is open to everybody in the room, so it never gets administrator rights.
		bool IsSuitableForPanel(const Auth::GroupRegistry& groups, const std::string& group)
		{
			const auto entitlements = groups.ResolveEffectiveEntitlements({}, { group });
			return entitlements.Permits(Auth::Vocabulary::EQUIPMENT_VIEW) && !entitlements.Permits(Auth::Vocabulary::SYSTEM_ADMIN);
		}
	}
	// unnamed namespace

	//=========================================================================
	// /api/auth/pairing
	//=========================================================================

	WebRoute_AuthPairing::WebRoute_AuthPairing(Auth::PanelPairing& pairing) :
		m_Pairing(pairing)
	{
	}

	HTTP::Response WebRoute_AuthPairing::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_AuthPairing::OnRequest", std::source_location::current());

		if (Verbs::post != req.method())
		{
			return MethodNotAllowed(req, "POST");
		}

		const auto started = m_Pairing.Start(std::string{ Routing::CurrentPeerIp() });
		if (!started.has_value())
		{
			return MakeErrorResponse(req, HTTP::Status::too_many_requests, "pairing_busy", "Too many panels wait for an approval. Try again later.");
		}

		return MakeJsonResponse(req, HTTP::Status::created, nlohmann::json{ { "request_id", started->RequestId }, { "code", started->Code }, { "expires_in", m_Pairing.Lifetime().count() } }.dump());
	}

	//=========================================================================
	// /api/auth/pairing/claim
	//=========================================================================

	WebRoute_AuthPairingClaim::WebRoute_AuthPairingClaim(Auth::PanelPairing& pairing, Auth::ApiKeyStore& keys, Auth::AuditLog& audit) :
		m_Pairing(pairing),
		m_Keys(keys),
		m_Audit(audit)
	{
	}

	HTTP::Response WebRoute_AuthPairingClaim::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_AuthPairingClaim::OnRequest", std::source_location::current());

		if (Verbs::post != req.method())
		{
			return MethodNotAllowed(req, "POST");
		}

		auto claim = m_Pairing.Collect(TextField(nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false), "request_id"));

		if (Auth::PanelPairing::ClaimState::Pending == claim.State)
		{
			return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "status", "pending" } }.dump());
		}

		if (Auth::PanelPairing::ClaimState::Approved != claim.State)
		{
			return UnknownRequest(req);
		}

		std::string key_id;
		const auto token = m_Keys.CreateForGroup(claim.Approved.Label, std::move(claim.Approved.Group), key_id);

		m_Audit.Record(MakeAdminAuditEvent(claim.Approved.ApprovedBy, "auth.panel_paired", "apikey", key_id, Routing::CurrentPeerIp(), claim.Approved.Label));

		return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "status", "approved" }, { "token", token } }.dump());
	}

	//=========================================================================
	// /api/pairing
	//=========================================================================

	WebRoute_Pairing::WebRoute_Pairing(Auth::PanelPairing& pairing, Auth::GroupStore& groups, Auth::AuditLog& audit) :
		m_Pairing(pairing),
		m_Groups(groups),
		m_Audit(audit)
	{
	}

	HTTP::Response WebRoute_Pairing::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Pairing::OnRequest", std::source_location::current());

		if (Verbs::get == req.method())
		{
			auto requests = nlohmann::json::array();
			for (const auto& waiting : m_Pairing.WaitingRequests())
			{
				requests.push_back({ { "code", waiting.Code }, { "peer_ip", waiting.PeerIp }, { "expires_in", waiting.ExpiresIn.count() } });
			}
			return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "requests", std::move(requests) } }.dump());
		}

		if (Verbs::post != req.method())
		{
			return MethodNotAllowed(req, "GET, POST");
		}

		const auto body = nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false);
		const auto code = TextField(body, "code");

		if (code.empty() || !body.contains("approve") || !body["approve"].is_boolean())
		{
			return MakeErrorResponse(req, HTTP::Status::bad_request, "invalid_request", "Expected a 'code', and 'approve' that is true or false");
		}

		const std::string actor{ Routing::CurrentSubject().Id };

		if (!body["approve"].get<bool>())
		{
			if (!m_Pairing.Refuse(code))
			{
				return UnknownRequest(req);
			}
			m_Audit.Record(MakeAdminAuditEvent(actor, "auth.panel_refused", "pairing", code, Routing::CurrentPeerIp()));
			return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "approved", false } }.dump());
		}

		auto label = TextField(body, "label");
		auto group = TextField(body, "target_group");

		if (label.empty() || group.empty())
		{
			return MakeErrorResponse(req, HTTP::Status::bad_request, "invalid_request", "A panel needs a 'label' and a 'target_group'");
		}

		if (!m_Groups.Registry().Find(group).has_value())
		{
			return MakeErrorResponse(req, HTTP::Status::bad_request, "unknown_group", "The 'target_group' does not exist");
		}
		if (!IsSuitableForPanel(m_Groups.Registry(), group))
		{
			return MakeErrorResponse(req, HTTP::Status::bad_request, "group_not_suitable", "The group of a panel must have 'equipment.view', and cannot have 'system.admin'");
		}
		if (!m_Pairing.Approve(code, { .Label = std::move(label), .Group = group, .ApprovedBy = actor }))
		{
			return UnknownRequest(req);
		}

		m_Audit.Record(MakeAdminAuditEvent(actor, "auth.panel_approved", "pairing", code, Routing::CurrentPeerIp(), std::format("target group {}", group)));
		return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "approved", true } }.dump());
	}

}
// namespace AqualinkAutomate::HTTP
