#pragma once

#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <boost/beast/http/verb.hpp>

#include "auth/audit_log.h"
#include "auth/entitlement_vocabulary.h"
#include "http/server/server_types.h"
#include "interfaces/iwebroute.h"
#include "kernel/feature_switch.h"
#include "options/saved_settings.h"

namespace AqualinkAutomate::HTTP
{
	inline constexpr char PANEL_FEATURES_ROUTE_URL[] = "/api/panel-features";

	// A feature that not all panels have, and that a person can turn on or off.
	struct PanelFeatureStatus
	{
		std::string Id{};
		std::string Option{};            // The option that selects it.
		std::string MinimumRevision{};
		std::string Support{};           // "supported", "too_old" or "revision_unknown".
		std::string Evidence{};          // "tested", "recorded" or "claimed".
		std::string EvidenceRevision{};
		bool DisturbsIAqualink{ false }; // There is a real iAqualink, and the feature can take its status pages.
		Kernel::FeatureSwitch Selected{ Kernel::FeatureSwitch::Auto };   // For the next start.
		bool Active{ false };            // Now.
	};

	// What the route works with.
	struct PanelFeaturesRouteContext
	{
		Options::SavedSettings Saved{};           // As they were at the start.
		std::function<std::string()> Revision{};  // Empty until the panel shows it.
		std::function<bool()> CanSend{};          // False in listen-only mode.

		// The features if the application starts with these saved settings, or why it would not start.
		std::function<std::expected<std::vector<PanelFeatureStatus>, std::string>(const Options::SettingsEntries&)> Evaluate{};

		std::shared_ptr<Auth::AuditLog> Audit{};  // Null without the identity system.
	};

	// GET -> { revision, can_send, change_blocked, restart_required, features }.
	// PUT -> save selections for the next start: { features: { <id>: "auto" | "on" | "off" }, accept_risk }.
	class WebRoute_PanelFeatures : public Interfaces::IWebRoute<PANEL_FEATURES_ROUTE_URL>
	{
	public:
		explicit WebRoute_PanelFeatures(PanelFeaturesRouteContext context);

		HTTP::Response OnRequest(const HTTP::Request& req) final;

		Interfaces::AccessRequirement RequiredAccess(boost::beast::http::verb) const override
		{
			return { .Action = Auth::Vocabulary::SYSTEM_ADMIN };
		}

	private:
		HTTP::Response Save(const HTTP::Request& req, const Options::SettingsEntries& on_disk, const std::vector<PanelFeatureStatus>& features) const;
		Options::SettingsEntries SettingsOnDisk() const;

		// True if a start with these settings selects something different from this start.
		bool NeedsRestart(const std::vector<PanelFeatureStatus>& features) const;

		PanelFeaturesRouteContext m_Context;
	};

}
// namespace AqualinkAutomate::HTTP
