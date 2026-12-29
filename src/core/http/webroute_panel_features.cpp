#include <algorithm>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <source_location>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/routing/routing.h"
#include "http/webroute_admin_helpers.h"
#include "http/webroute_panel_features.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		using Kernel::FeatureSwitch;

		std::string_view NameOf(FeatureSwitch value)
		{
			switch (value)
			{
			case FeatureSwitch::On:  return "on";
			case FeatureSwitch::Off: return "off";
			case FeatureSwitch::Auto:
			default:                 return "auto";
			}
		}

		std::optional<FeatureSwitch> SwitchFrom(const nlohmann::json& value)
		{
			for (const auto candidate : { FeatureSwitch::Auto, FeatureSwitch::On, FeatureSwitch::Off })
			{
				if (value.is_string() && (value.get_ref<const std::string&>() == NameOf(candidate)))
				{
					return candidate;
				}
			}
			return std::nullopt;
		}
	}
	// unnamed namespace

	WebRoute_PanelFeatures::WebRoute_PanelFeatures(PanelFeaturesRouteContext context) :
		m_Context(std::move(context))
	{
	}

	HTTP::Response WebRoute_PanelFeatures::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_PanelFeatures::OnRequest", std::source_location::current());

		if ((Verbs::get != req.method()) && (Verbs::put != req.method()))
		{
			return MakeErrorResponse(req, HTTP::Status::method_not_allowed, "method_not_allowed", "Method not allowed. Use GET, PUT.", { { "allowed", "GET, PUT" } });
		}

		auto on_disk = SettingsOnDisk();
		auto features = m_Context.Evaluate(on_disk);
		if (!features.has_value())
		{
			// The start ignored them for the same reason.
			LogWarning(Channel::Web, std::format("Panel features: the saved settings are not used: {}", features.error()));
			on_disk.clear();
			features = m_Context.Evaluate(on_disk);
			if (!features.has_value())
			{
				return MakeErrorResponse(req, HTTP::Status::internal_server_error, "settings_unreadable", features.error());
			}
		}

		if (Verbs::put == req.method())
		{
			return Save(req, on_disk, *features);
		}

		auto list = nlohmann::json::array();
		for (const auto& feature : *features)
		{
			list.push_back(
				{
					{ "id", feature.Id },
					{ "minimum_revision", feature.MinimumRevision },
					{ "support", feature.Support },
					{ "evidence", feature.Evidence },
					{ "evidence_revision", feature.EvidenceRevision },
					{ "disturbs_iaqualink", feature.DisturbsIAqualink },
					{ "selected", NameOf(feature.Selected) },
					{ "active", feature.Active },
					{ "locked", m_Context.Saved.IsLocked(feature.Option) }
				});
		}

		const auto revision = m_Context.Revision();
		const nlohmann::json status
		{
			{ "revision", revision.empty() ? nlohmann::json(nullptr) : nlohmann::json(revision) },
			{ "can_send", m_Context.CanSend() },
			{ "change_blocked", m_Context.Saved.File.empty() ? nlohmann::json("no_settings_file") : nlohmann::json(nullptr) },
			{ "restart_required", NeedsRestart(*features) },
			{ "features", std::move(list) }
		};
		return MakeJsonResponse(req, HTTP::Status::ok, status.dump());
	}

	HTTP::Response WebRoute_PanelFeatures::Save(const HTTP::Request& req, const Options::SettingsEntries& on_disk, const std::vector<PanelFeatureStatus>& features) const
	{
		if (m_Context.Saved.File.empty())
		{
			return MakeErrorResponse(req, HTTP::Status::conflict, "no_settings_file", "There is no place to save settings. Set --settings-file.");
		}

		const auto body = nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false);
		if (!body.is_object() || !body.contains("features") || !body["features"].is_object() || body["features"].empty())
		{
			return MakeErrorResponse(req, HTTP::Status::bad_request, "invalid_request", "'features' must be an object with one or more features");
		}
		const auto accepted = body.find("accept_risk");
		const bool is_risk_accepted = (body.end() != accepted) && accepted->is_boolean() && accepted->get<bool>();

		std::map<std::string, FeatureSwitch, std::less<>> selections;   // by option
		for (const auto& feature : features)
		{
			selections.emplace(feature.Option, feature.Selected);
		}

		auto entries = on_disk;
		std::string changes;
		for (const auto& [id, value] : body["features"].items())
		{
			const auto feature = std::ranges::find(features, id, &PanelFeatureStatus::Id);
			const auto selected = SwitchFrom(value);
			if ((features.end() == feature) || !selected.has_value())
			{
				return MakeErrorResponse(req, HTTP::Status::bad_request, "invalid_request", std::format("'{}' must be a known feature with the value auto, on or off", id));
			}
			if (*selected == feature->Selected)
			{
				continue;
			}
			if (m_Context.Saved.IsLocked(feature->Option))
			{
				return MakeErrorResponse(req, HTTP::Status::conflict, "setting_locked", std::format("'{}' is set on the command line and cannot be changed here", id));
			}
			if ((FeatureSwitch::On == *selected) && (("supported" != feature->Support) || feature->DisturbsIAqualink) && !is_risk_accepted)
			{
				return MakeErrorResponse(req, HTTP::Status::conflict, "risk_not_accepted", std::format("'{}' can fail on this panel, or put the real iAqualink offline. To turn it on, send accept_risk", id));
			}
			selections[feature->Option] = *selected;
			changes += std::format("{}{}={}", changes.empty() ? "" : ", ", id, NameOf(*selected));

			// A saved option replaces its whole group in the configuration file.
			for (const auto& member : Options::SavedOptionGroup(feature->Option))
			{
				entries[std::string{ member }] = "";
			}
		}

		for (const auto& [option, selected] : selections)
		{
			if (const auto entry = entries.find(option); entries.end() != entry)
			{
				entry->second = NameOf(selected);
			}
		}

		const auto result = m_Context.Evaluate(entries);
		if (!result.has_value())
		{
			return MakeErrorResponse(req, HTTP::Status::unprocessable_entity, "settings_invalid", result.error());
		}

		if (!changes.empty())
		{
			if (const auto written = Options::WriteSavedSettings(m_Context.Saved.File, entries); !written.has_value())
			{
				LogError(Channel::Web, std::format("Panel features: failed to save the settings: {}", written.error()));
				return MakeErrorResponse(req, HTTP::Status::internal_server_error, "settings_write_failed", written.error());
			}

			LogInfo(Channel::Web, std::format("Panel features: saved {}; this applies after a restart", changes));
			if (nullptr != m_Context.Audit)
			{
				m_Context.Audit->Record(MakeAdminAuditEvent(Routing::CurrentSubject().Id, "panel_features.saved", "settings", "", Routing::CurrentPeerIp(), changes));
			}
		}
		return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "restart_required", NeedsRestart(*result) } }.dump());
	}

	Options::SettingsEntries WebRoute_PanelFeatures::SettingsOnDisk() const
	{
		return Options::ReadSavedSettings(m_Context.Saved.File).value_or(m_Context.Saved.Entries);
	}

	bool WebRoute_PanelFeatures::NeedsRestart(const std::vector<PanelFeatureStatus>& features) const
	{
		const auto at_start = m_Context.Evaluate(m_Context.Saved.Entries);
		return at_start.has_value() && !std::ranges::equal(features, *at_start, {}, &PanelFeatureStatus::Selected, &PanelFeatureStatus::Selected);
	}

}
// namespace AqualinkAutomate::HTTP
