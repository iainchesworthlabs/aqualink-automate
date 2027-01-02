#pragma once

#include <memory>

#include <boost/beast/http/verb.hpp>

#include "auth/audit_log.h"
#include "auth/entitlement_vocabulary.h"
#include "http/wall_panels.h"
#include "interfaces/iwebroute.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char WALL_PANELS_ROUTE_URL[] = "/api/wall-panels";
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

	// POST from a panel, two times a minute: { id, version, phase, percent, problem, handled } ->
	// 200 { upgrade: null | { request, version } }.
	class WebRoute_WallPanelsReport : public Interfaces::IWebRoute<WALL_PANELS_REPORT_ROUTE_URL>
	{
	public:
		explicit WebRoute_WallPanelsReport(std::shared_ptr<WallPanels> panels);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		// Each group of a panel has this entitlement.
		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::EQUIPMENT_VIEW };
		}

	private:
		std::shared_ptr<WallPanels> m_Panels;
	};

}
// namespace AqualinkAutomate::HTTP
