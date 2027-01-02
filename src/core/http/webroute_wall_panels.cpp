#include <optional>
#include <source_location>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/routing/routing.h"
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
					{ "name", panel.Last.Name },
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
			return MakeErrorResponse(req, HTTP::Status::not_found, "wall_panel_not_found", "No wall panel with this id reported to the application.");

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

		WallPanels::Report report
		{
			.Id = TextField(body, "id"),
			.Name = (Auth::SubjectProvider::ApiKey == subject.Provider) ? subject.Username : std::string{},
			.PeerIp = std::string{ Routing::CurrentPeerIp() },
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
