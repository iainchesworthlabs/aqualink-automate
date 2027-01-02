#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include <boost/beast/http/verb.hpp>

#include "auth/audit_log.h"
#include "auth/entitlement_vocabulary.h"
#include "http/wall_panels.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char WALL_PANELS_ROUTE_URL[] = "/api/wall-panels";
	inline constexpr char WALL_PANEL_ROUTE_URL[] = "/api/wall-panels/{panel_id}";
	inline constexpr char WALL_PANELS_REPORT_ROUTE_URL[] = "/api/wall-panels/report";

	// GET -> { software_version, panels }.
	// POST { id } -> 202 { version }: ask a panel to install the version of this application.
	class WebRoute_WallPanels : public Interfaces::IWebRoute<WALL_PANELS_ROUTE_URL>
	{
	public:
		// `audit` is null without the identity system.
		WebRoute_WallPanels(std::shared_ptr<WallPanels> panels, std::shared_ptr<Auth::AuditLog> audit);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}

	private:
		std::shared_ptr<WallPanels> m_Panels;
		std::shared_ptr<Auth::AuditLog> m_Audit;
	};

	// PATCH { name?, locked? } -> 204: give a panel a name, or lock or unlock it.
	// DELETE -> 204: remove a panel from the list. An approved panel loses its key, so it
	// needs a new approval. A panel without a key that still reports gets 409, because it
	// would come back with its next report.
	class WebRoute_WallPanel : public Interfaces::IWebRoute<WALL_PANEL_ROUTE_URL>
	{
	public:
		// False if the key does not exist any more.
		using RevokeKey = std::function<bool(std::string_view key_id)>;

		// `audit` and `revoke_key` are null without the identity system.
		WebRoute_WallPanel(std::shared_ptr<WallPanels> panels, std::shared_ptr<Auth::AuditLog> audit, RevokeKey revoke_key);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}

	private:
		HTTP::Response OnChange(const HTTP::Request& req, const WallPanels::Panel& panel);
		HTTP::Response OnRemove(const HTTP::Request& req, const WallPanels::Panel& panel);
		void Record(const char* action, const std::string& panel_id, std::string detail = {}) const;

	private:
		std::shared_ptr<WallPanels> m_Panels;
		std::shared_ptr<Auth::AuditLog> m_Audit;
		RevokeKey m_RevokeKey;
	};

	// POST from a panel, two times a minute: { id, version, phase, percent, problem, handled, kind? } ->
	// 200 { upgrade: null | { request, version } }.
	class WebRoute_WallPanelsReport : public Interfaces::IWebRoute<WALL_PANELS_REPORT_ROUTE_URL>
	{
	public:
		explicit WebRoute_WallPanelsReport(std::shared_ptr<WallPanels> panels);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		// Each group of a panel has this entitlement.
		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::EQUIPMENT_VIEW, .AllowedWhenLocked = true };
		}

	private:
		std::shared_ptr<WallPanels> m_Panels;
	};

}
// namespace AqualinkAutomate::HTTP
