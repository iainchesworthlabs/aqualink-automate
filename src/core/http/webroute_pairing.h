#pragma once

#include <boost/beast/http/verb.hpp>

#include "auth/api_key_store.h"
#include "auth/audit_log.h"
#include "auth/entitlement_vocabulary.h"
#include "auth/group_store.h"
#include "auth/panel_pairing.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char AUTH_PAIRING_ROUTE_URL[] = "/api/auth/pairing";
	inline constexpr char AUTH_PAIRING_CLAIM_ROUTE_URL[] = "/api/auth/pairing/claim";
	inline constexpr char PAIRING_ROUTE_URL[] = "/api/pairing";

	// POST -> 201 { request_id, code, expires_in } | 429 (too many panels wait).
	// Open: this is how a panel without a login asks for one.
	class WebRoute_AuthPairing : public Interfaces::IWebRoute<AUTH_PAIRING_ROUTE_URL>
	{
	public:
		explicit WebRoute_AuthPairing(Auth::PanelPairing& pairing);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

	private:
		Auth::PanelPairing& m_Pairing;
	};

	// POST { request_id } -> 200 { status: "pending" } | 200 { status: "approved", token } |
	// 404 (unknown, expired or refused). The token is a new API key, given one time.
	class WebRoute_AuthPairingClaim : public Interfaces::IWebRoute<AUTH_PAIRING_CLAIM_ROUTE_URL>
	{
	public:
		WebRoute_AuthPairingClaim(Auth::PanelPairing& pairing, Auth::ApiKeyStore& keys, Auth::AuditLog& audit);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

	private:
		Auth::PanelPairing& m_Pairing;
		Auth::ApiKeyStore& m_Keys;
		Auth::AuditLog& m_Audit;
	};

	// The administrator's side. GET lists the panels that wait; POST { code, approve,
	// label, target_group } decides about one of them. The panel gets the entitlements of
	// the group, and follows later changes to it.
	class WebRoute_Pairing : public Interfaces::IWebRoute<PAIRING_ROUTE_URL>
	{
	public:
		WebRoute_Pairing(Auth::PanelPairing& pairing, Auth::GroupStore& groups, Auth::AuditLog& audit);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}

	private:
		Auth::PanelPairing& m_Pairing;
		Auth::GroupStore& m_Groups;
		Auth::AuditLog& m_Audit;
	};

}
// namespace AqualinkAutomate::HTTP
