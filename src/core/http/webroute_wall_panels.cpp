#include <optional>
#include <source_location>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/routing/routing.h"
#include "http/server/server_fields.h"
#include "http/webroute_admin_helpers.h"
#include "http/webroute_wall_panels.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "version/version.h"

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		std::string TextField(const nlohmann::json& body, const char* name)
		{
			const auto it = body.is_object() ? body.find(name) : body.end();
			return ((body.end() != it) && it->is_string()) ? it->get<std::string>() : std::string{};
		}

		HTTP::Response InvalidRequest(const HTTP::Request& req, const char* message)
		{
			return MakeErrorResponse(req, HTTP::Status::bad_request, "invalid_request", message);
		}

		HTTP::Response NotFound(const HTTP::Request& req)
		{
			return MakeErrorResponse(req, HTTP::Status::not_found, "wall_panel_not_found", "No wall panel with this id reported to the application.");
		}

		HTTP::Response NoContent(const HTTP::Request& req)
		{
			HTTP::Response resp{ HTTP::Status::no_content, req.version() };
			resp.set(boost::beast::http::field::server, ServerFields::Server());
			resp.keep_alive(req.keep_alive());
			resp.prepare_payload();
			return resp;
		}

		// To lock this panel would also lock the person who asks.
		bool HasAddressOfTheRequest(const WallPanels::Panel& panel)
		{
			return panel.Last.KeyId.empty() && !panel.Last.PeerIp.empty() && (panel.Last.PeerIp == Routing::CurrentPeerIp());
		}
	}
	// unnamed namespace

	//=========================================================================
	// /api/wall-panels
	//=========================================================================

	WebRoute_WallPanels::WebRoute_WallPanels(std::shared_ptr<WallPanels> panels, std::shared_ptr<Auth::AuditLog> audit) :
		m_Panels(std::move(panels)),
		m_Audit(std::move(audit))
	{
	}

	HTTP::Response WebRoute_WallPanels::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_WallPanels::OnRequest", std::source_location::current());

		const auto version = Version::VersionInfo::ProjectVersionFull();

		if (Verbs::get == req.method())
		{
			auto panels = nlohmann::json::array();
			for (const auto& panel : m_Panels->List())
			{
				panels.push_back({
					{ "id", panel.Last.Id },
					{ "name", panel.Name.empty() ? panel.Last.Name : panel.Name },
					{ "kind", panel.Last.Kind },
					{ "approved", !panel.Last.KeyId.empty() },
					{ "locked", panel.Locked },
					{ "same_address", HasAddressOfTheRequest(panel) },
					{ "peer_ip", panel.Last.PeerIp },
					{ "version", panel.Last.Version },
					{ "phase", panel.Last.Phase },
					{ "percent", panel.Last.Percent },
					{ "problem", panel.Last.Problem },
					{ "online", m_Panels->IsOnline(panel) },
					{ "seen_seconds_ago", m_Panels->SinceSeen(panel).count() },
					{ "upgrade_waits", panel.Waiting.has_value() },
				});
			}
			return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "software_version", version }, { "panels", std::move(panels) } }.dump());
		}

		if (Verbs::post != req.method())
		{
			return MakeErrorResponse(req, HTTP::Status::method_not_allowed, "method_not_allowed", "Method not allowed. Use GET, POST.", { { "allowed", "GET, POST" } });
		}

		const auto id = TextField(nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false), "id");
		if (id.empty())
		{
			return InvalidRequest(req, "Expected the 'id' of a panel");
		}

		switch (m_Panels->Ask(id, version))
		{
		case WallPanels::Asked::Unknown:
			return NotFound(req);

		case WallPanels::Asked::NoUpgrade:
			return MakeErrorResponse(req, HTTP::Status::conflict, "wall_panel_no_upgrade", "This screen is a browser. It has no panel software to upgrade.");

		case WallPanels::Asked::Offline:
			return MakeErrorResponse(req, HTTP::Status::conflict, "wall_panel_offline", "The wall panel does not report at this time.");

		case WallPanels::Asked::Accepted:
			break;
		}

		if (nullptr != m_Audit)
		{
			m_Audit->Record(MakeAdminAuditEvent(Routing::CurrentSubject().Id, "wall_panel.upgrade", "wall_panel", id, Routing::CurrentPeerIp(), version));
		}

		return MakeJsonResponse(req, HTTP::Status::accepted, nlohmann::json{ { "version", version } }.dump());
	}

	//=========================================================================
	// /api/wall-panels/{panel_id}
	//=========================================================================

	WebRoute_WallPanel::WebRoute_WallPanel(std::shared_ptr<WallPanels> panels, std::shared_ptr<Auth::AuditLog> audit, RevokeKey revoke_key) :
		m_Panels(std::move(panels)),
		m_Audit(std::move(audit)),
		m_RevokeKey(std::move(revoke_key))
	{
	}

	HTTP::Response WebRoute_WallPanel::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_WallPanel::OnRequest", std::source_location::current());

		if ((Verbs::patch != req.method()) && (Verbs::delete_ != req.method()))
		{
			return MakeErrorResponse(req, HTTP::Status::method_not_allowed, "method_not_allowed", "Method not allowed. Use PATCH, DELETE.", { { "allowed", "PATCH, DELETE" } });
		}

		const auto panel = m_Panels->Find(AdminRoutePathParam(req).value_or(""));
		if (!panel.has_value())
		{
			return NotFound(req);
		}

		return (Verbs::patch == req.method()) ? OnChange(req, *panel) : OnRemove(req, *panel);
	}

	HTTP::Response WebRoute_WallPanel::OnChange(const HTTP::Request& req, const WallPanels::Panel& panel)
	{
		const auto body = nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false);
		if (!body.is_object() || (!body.contains("name") && !body.contains("locked")))
		{
			return InvalidRequest(req, "Expected 'name' or 'locked'");
		}

		std::optional<std::string> name;
		if (body.contains("name"))
		{
			if (!body["name"].is_string() || (body["name"].get_ref<const std::string&>().size() > WallPanels::MAX_NAME))
			{
				return InvalidRequest(req, "The 'name' must be a text of 160 bytes or less");
			}
			name = body["name"].get<std::string>();
		}

		std::optional<bool> locked;
		if (body.contains("locked"))
		{
			if (!body["locked"].is_boolean())
			{
				return InvalidRequest(req, "'locked' must be true or false");
			}
			locked = body["locked"].get<bool>();
			if (*locked && HasAddressOfTheRequest(panel))
			{
				return MakeErrorResponse(req, HTTP::Status::conflict, "wall_panel_same_address", "You have the same network address as this panel, so the lock would also lock you.");
			}
		}

		m_Panels->Change(panel.Last.Id, std::move(name), locked);
		if (locked.has_value() && (*locked != panel.Locked))
		{
			Record(*locked ? "wall_panel.lock" : "wall_panel.unlock", panel.Last.Id);
		}
		return NoContent(req);
	}

	HTTP::Response WebRoute_WallPanel::OnRemove(const HTTP::Request& req, const WallPanels::Panel& panel)
	{
		if (!panel.Last.KeyId.empty() && m_RevokeKey)
		{
			(void)m_RevokeKey(panel.Last.KeyId);
		}
		else if (m_Panels->IsOnline(panel))
		{
			return MakeErrorResponse(req, HTTP::Status::conflict, "wall_panel_online", "This panel is connected, so it would come back to the list.");
		}

		m_Panels->Remove(panel.Last.Id);
		Record("wall_panel.remove", panel.Last.Id, panel.Last.KeyId);
		return NoContent(req);
	}

	void WebRoute_WallPanel::Record(const char* action, const std::string& panel_id, std::string detail) const
	{
		if (nullptr != m_Audit)
		{
			m_Audit->Record(MakeAdminAuditEvent(Routing::CurrentSubject().Id, action, "wall_panel", panel_id, Routing::CurrentPeerIp(), std::move(detail)));
		}
	}

	//=========================================================================
	// /api/wall-panels/report
	//=========================================================================

	WebRoute_WallPanelsReport::WebRoute_WallPanelsReport(std::shared_ptr<WallPanels> panels) :
		m_Panels(std::move(panels))
	{
	}

	HTTP::Response WebRoute_WallPanelsReport::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_WallPanelsReport::OnRequest", std::source_location::current());

		if (Verbs::post != req.method())
		{
			return MakeErrorResponse(req, HTTP::Status::method_not_allowed, "method_not_allowed", "Method not allowed. Use POST.", { { "allowed", "POST" } });
		}

		const auto body = nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false);
		if (!body.is_object() || !body.contains("percent") || !body["percent"].is_number_unsigned())
		{
			return InvalidRequest(req, "Expected the report of a wall panel");
		}

		// Only the key of a panel has a name that a person gave to the panel.
		const auto& subject = Routing::CurrentSubject();
		const bool has_key = (Auth::SubjectProvider::ApiKey == subject.Provider);

		WallPanels::Report report
		{
			.Id = TextField(body, "id"),
			.Name = has_key ? subject.Username : std::string{},
			.PeerIp = std::string{ Routing::CurrentPeerIp() },
			.KeyId = has_key ? subject.Id : std::string{},
			.Kind = body.contains("kind") ? TextField(body, "kind") : std::string{ "panel" },
			.Version = TextField(body, "version"),
			.Phase = TextField(body, "phase"),
			.Problem = TextField(body, "problem"),
			.Percent = body["percent"].get<std::uint32_t>(),
			.Handled = TextField(body, "handled"),
		};

		if (!WallPanels::IsValid(report))
		{
			return InvalidRequest(req, "A value in the report of the wall panel is incorrect");
		}

		std::optional<WallPanels::Request> waiting;
		if (!m_Panels->Update(std::move(report), waiting))
		{
			return MakeErrorResponse(req, HTTP::Status::too_many_requests, "too_many_wall_panels", "Too many wall panels report to the application.");
		}

		auto upgrade = waiting.has_value() ? nlohmann::json{ { "request", waiting->Id }, { "version", waiting->Version } } : nlohmann::json(nullptr);
		return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "upgrade", std::move(upgrade) } }.dump());
	}

}
// namespace AqualinkAutomate::HTTP
