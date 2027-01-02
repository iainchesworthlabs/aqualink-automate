#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <magic_enum/magic_enum.hpp>

#include "alerting/webhook_config.h"
#include "energy/energy_settings.h"
#include "kernel/hub_locator.h"
#include "kernel/preferences_hub.h"
#include "logging/logging.h"
#include "preferences/preferences_service.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "utility/atomic_file.h"
#include "utility/json_integer.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Preferences
{
	namespace
	{
		// The next Save() rewrites the whole file, so a file Load() rejected would be
		// lost for good. Keep a copy the user can repair.
		void KeepCopyOfDamagedFile(const std::string& preferences_file)
		{
			if (const auto copy = Utility::PreserveDamagedFile(preferences_file); copy.has_value())
			{
				LogWarning(Channel::Main, [&copy] { return std::format("Kept a copy of the damaged preferences file at {}", copy->string()); });
			}
			else
			{
				LogError(Channel::Main, [&preferences_file] { return std::format("Could not keep a copy of the damaged preferences file {}", preferences_file); });
			}
		}

		// The alert fields of PreferencesHub, held together so that they validate and
		// commit as one.
		struct AlertPreferences
		{
			std::uint32_t salt_low_ppm;
			std::uint32_t comms_timeout_seconds;
			Alerting::WebhookConfig webhook;
			std::uint32_t webhook_repeat_hours;
		};

		// Each ValidateXxx helper mirrors one field block of ApplyJson: it either
		// leaves the out-param untouched (field absent) or, after validating, writes
		// the accepted value into it. On any invalid field it sets error/error_code
		// and returns false so the caller can abort before committing anything.

		bool ValidateTemperatureUnits(const nlohmann::json& json, Kernel::TemperatureUnits& units, std::string& error, std::string& error_code)
		{
			if (!json.contains("temperature_units"))
			{
				return true;
			}
			if (!json["temperature_units"].is_string())
			{
				error = "temperature_units must be 'Celsius' or 'Fahrenheit'";
				error_code = "invalid_temperature_units";
				return false;
			}
			auto parsed = magic_enum::enum_cast<Kernel::TemperatureUnits>(json["temperature_units"].get<std::string>());
			if (!parsed.has_value())
			{
				error = "temperature_units must be 'Celsius' or 'Fahrenheit'";
				error_code = "invalid_temperature_units";
				return false;
			}
			units = parsed.value();
			return true;
		}

		bool ValidateAlert(const nlohmann::json& json, bool from_file, AlertPreferences& alert, std::string& error, std::string& error_code)
		{
			if (!(json.contains("alert") && json["alert"].is_object()))
			{
				return true;
			}
			const auto& a = json["alert"];
			if (a.contains("salt_low_ppm"))
			{
				if (!a["salt_low_ppm"].is_number_integer() || a["salt_low_ppm"].get<std::int64_t>() < 0 || a["salt_low_ppm"].get<std::int64_t>() > 6000)
				{
					error = "alert.salt_low_ppm must be 0..6000";
					error_code = "invalid_salt_low_ppm";
					return false;
				}
				alert.salt_low_ppm = a["salt_low_ppm"].get<std::uint32_t>();
			}
			if (a.contains("comms_timeout_seconds"))
			{
				const auto timeout = Utility::IntegerInRange<std::uint32_t>(a["comms_timeout_seconds"], 1);
				if (!timeout.has_value())
				{
					error = std::format("alert.comms_timeout_seconds must be 1..{}", std::numeric_limits<std::uint32_t>::max());
					error_code = "invalid_comms_timeout";
					return false;
				}
				alert.comms_timeout_seconds = timeout.value();
			}
			if (a.contains("webhook_url"))
			{
				if (!a["webhook_url"].is_string())
				{
					error = "alert.webhook_url must be empty or an absolute http/https URL";
					error_code = "invalid_webhook_url";
					return false;
				}
				const auto url = a["webhook_url"].get<std::string>();
				if (!url.empty() && !Alerting::IsValidWebhookUrl(url))
				{
					error = "alert.webhook_url must be empty or an absolute http/https URL";
					error_code = "invalid_webhook_url";
					return false;
				}

				// The stored authorization belongs to the server it was entered for. Do not
				// send it to a different one because only the URL was changed.
				if (!from_file && !Alerting::IsSameWebhookServer(alert.webhook.url, url))
				{
					alert.webhook.authorization.clear();
				}
				alert.webhook.url = url;
			}
			if (a.contains("webhook_format"))
			{
				const auto format = a["webhook_format"].is_string() ? Alerting::WebhookFormatFromName(a["webhook_format"].get_ref<const std::string&>()) : std::nullopt;
				if (!format.has_value())
				{
					error = "alert.webhook_format must be 'json' or 'ntfy'";
					error_code = "invalid_webhook_format";
					return false;
				}
				alert.webhook.format = format.value();
			}
			if (a.contains("webhook_authorization"))
			{
				if (!a["webhook_authorization"].is_string() || !Alerting::IsValidWebhookAuthorization(a["webhook_authorization"].get_ref<const std::string&>()))
				{
					error = "alert.webhook_authorization must be a string of printable ASCII characters";
					error_code = "invalid_webhook_authorization";
					return false;
				}
				alert.webhook.authorization = a["webhook_authorization"].get<std::string>();
			}
			if (a.contains("webhook_repeat_hours"))
			{
				if (!a["webhook_repeat_hours"].is_number_integer() || a["webhook_repeat_hours"].get<std::int64_t>() < 0 || a["webhook_repeat_hours"].get<std::int64_t>() > Alerting::WEBHOOK_REPEAT_HOURS_MAX)
				{
					error = std::format("alert.webhook_repeat_hours must be 0..{}", Alerting::WEBHOOK_REPEAT_HOURS_MAX);
					error_code = "invalid_webhook_repeat_hours";
					return false;
				}
				alert.webhook_repeat_hours = a["webhook_repeat_hours"].get<std::uint32_t>();
			}
			return true;
		}

		bool ValidateHistory(const nlohmann::json& json, std::uint32_t& retention, std::string& error, std::string& error_code)
		{
			if (!(json.contains("history") && json["history"].is_object()))
			{
				return true;
			}
			if (const auto& h = json["history"]; h.contains("retention_days"))
			{
				const auto days = Utility::IntegerInRange<std::uint32_t>(h["retention_days"], 1);
				if (!days.has_value())
				{
					error = std::format("history.retention_days must be 1..{}", std::numeric_limits<std::uint32_t>::max());
					error_code = "invalid_retention_days";
					return false;
				}
				retention = days.value();
			}
			return true;
		}

		bool ValidateLocation(const nlohmann::json& json, std::optional<Scheduling::GeoLocation>& location, std::string& error, std::string& error_code)
		{
			if (!json.contains("location"))
			{
				return true;
			}

			const auto& l = json["location"];
			if (l.is_null())
			{
				location.reset();
				return true;
			}

			const auto in_range = [&l](const char* key, double limit)
			{
				return l.contains(key) && l[key].is_number() && l[key].get<double>() >= -limit && l[key].get<double>() <= limit;
			};
			if (!l.is_object() || !in_range("latitude", 90.0) || !in_range("longitude", 180.0))
			{
				error = "location must be null or have a latitude of -90..90 and a longitude of -180..180";
				error_code = "invalid_location";
				return false;
			}
			location = Scheduling::GeoLocation{ .latitude = l["latitude"].get<double>(), .longitude = l["longitude"].get<double>() };
			return true;
		}

		bool ValidateLabelOverrides(const nlohmann::json& json, nlohmann::json& label_overrides, std::string& error, std::string& error_code)
		{
			if (!json.contains("label_overrides"))
			{
				return true;
			}
			if (!json["label_overrides"].is_object())
			{
				error = "label_overrides must be an object of canonical->display strings";
				error_code = "invalid_label_overrides";
				return false;
			}
			for (const auto& [canonical, display] : json["label_overrides"].items())
			{
				if (!display.is_string())
				{
					error = "label_overrides values must be strings";
					error_code = "invalid_label_overrides";
					return false;
				}
			}
			label_overrides = json["label_overrides"];
			return true;
		}

		bool ValidateAuxPresenceOverrides(const nlohmann::json& json, nlohmann::json& aux_presence_overrides, std::string& error, std::string& error_code)
		{
			if (!json.contains("aux_presence_overrides"))
			{
				return true;
			}
			if (!json["aux_presence_overrides"].is_object())
			{
				error = "aux_presence_overrides must be an object of aux-id->\"present\"/\"absent\" strings";
				error_code = "invalid_aux_presence_overrides";
				return false;
			}
			for (const auto& [aux_id, value] : json["aux_presence_overrides"].items())
			{
				if (!value.is_string() || (("present" != value.get_ref<const std::string&>()) && ("absent" != value.get_ref<const std::string&>())))
				{
					error = "aux_presence_overrides values must be \"present\" or \"absent\"";
					error_code = "invalid_aux_presence_overrides";
					return false;
				}
			}
			aux_presence_overrides = json["aux_presence_overrides"];
			return true;
		}

		// The optional devices and sensors of the Matter bridge (matter-bridge/src/device-map.ts).
		constexpr std::array<std::string_view, 5> MATTER_SENSORS{ "freeze_protection", "pool_problem", "service_mode", "heater_cooldown", "chlorinator" };

		bool ValidateMatterSensors(const nlohmann::json& json, std::vector<std::string>& matter_sensors, std::string& error, std::string& error_code)
		{
			if (!json.contains("matter_sensors"))
			{
				return true;
			}
			const auto& sensors = json["matter_sensors"];
			const auto is_known = [](const nlohmann::json& sensor)
			{
				return sensor.is_string() && (std::ranges::find(MATTER_SENSORS, sensor.get_ref<const std::string&>()) != MATTER_SENSORS.end());
			};
			if (!sensors.is_array() || !std::ranges::all_of(sensors, is_known))
			{
				error = "matter_sensors must be an array of freeze_protection, pool_problem, service_mode, heater_cooldown or chlorinator";
				error_code = "invalid_matter_sensors";
				return false;
			}
			matter_sensors = sensors.get<std::vector<std::string>>();
			return true;
		}

		bool ValidateShowAuxId(const nlohmann::json& json, bool& show_aux_id, std::string& error, std::string& error_code)
		{
			if (!json.contains("show_aux_id_in_label"))
			{
				return true;
			}
			if (!json["show_aux_id_in_label"].is_boolean())
			{
				error = "show_aux_id_in_label must be a boolean";
				error_code = "invalid_show_aux_id";
				return false;
			}
			show_aux_id = json["show_aux_id_in_label"].get<bool>();
			return true;
		}

		bool ValidateTracy(const nlohmann::json& json, std::optional<bool>& tracy, std::string& error, std::string& error_code)
		{
			if (!json.contains("tracy"))
			{
				return true;
			}
			if (json["tracy"].is_null())
			{
				tracy.reset();
				return true;
			}
			if (!json["tracy"].is_boolean())
			{
				error = "tracy must be null or a boolean";
				error_code = "invalid_tracy";
				return false;
			}
			tracy = json["tracy"].get<bool>();
			return true;
		}

		bool ValidateUi(const nlohmann::json& json, nlohmann::json& ui, std::string& error, std::string& error_code)
		{
			if (!json.contains("ui"))
			{
				return true;
			}
			if (!json["ui"].is_object())
			{
				error = "ui must be an object";
				error_code = "invalid_ui";
				return false;
			}
			// Shallow-merge at the top level so independent UI features (e.g.
			// ui.chemistryBands and ui.locale) can each PUT their own key
			// without clobbering the others; a null value deletes the key.
			if (!ui.is_object())
			{
				ui = nlohmann::json::object();
			}
			for (const auto& [key, value] : json["ui"].items())
			{
				if (value.is_null())
				{
					ui.erase(key);
				}
				else
				{
					ui[key] = value;
				}
			}
			return true;
		}

		bool ValidateSpaSwitchButtons(const nlohmann::json& json, nlohmann::json& spa_switch_buttons, std::string& error, std::string& error_code)
		{
			if (!json.contains("spa_switch_buttons"))
			{
				return true;
			}
			if (!json["spa_switch_buttons"].is_object())
			{
				error = "spa_switch_buttons must be an object of \"switch:button\"->function strings";
				error_code = "invalid_spa_switch_buttons";
				return false;
			}
			for (const auto& [key, function] : json["spa_switch_buttons"].items())
			{
				if (!function.is_string())
				{
					error = "spa_switch_buttons values must be strings";
					error_code = "invalid_spa_switch_buttons";
					return false;
				}
			}
			spa_switch_buttons = json["spa_switch_buttons"];
			return true;
		}
	}
	// unnamed namespace

	PreferencesService::PreferencesService(Kernel::HubLocator& hub_locator, const Options::Preferences::PreferencesSettings& settings) :
		m_Hub(hub_locator.Find<Kernel::PreferencesHub>()),
		m_Settings(settings)
	{
	}

	void PreferencesService::Seed(const Options::Alerting::AlertingSettings& alerting, std::uint32_t retention_days) const
	{
		if (!m_Hub) { return; }
		m_Hub->AlertSaltLowPpm = alerting.salt_low_ppm;
		m_Hub->AlertCommsTimeoutSeconds = alerting.comms_timeout_seconds;
		m_Hub->AlertWebhookUrl = alerting.webhook_url;
		m_Hub->AlertWebhookFormat = alerting.webhook_format;
		m_Hub->AlertWebhookAuthorization = alerting.webhook_authorization;
		m_Hub->AlertWebhookRepeatHours = alerting.webhook_repeat_hours;
		m_Hub->HistoryRetentionDays = retention_days;
	}

	void PreferencesService::Start()
	{
		if (m_Settings.preferences_file.empty())
		{
			return;
		}
		Load();
	}

	nlohmann::json PreferencesService::ToJson() const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("PreferencesService::ToJson", std::source_location::current());

		nlohmann::json json;
		if (!m_Hub) { return json; }

		json["temperature_units"] = std::string{ magic_enum::enum_name(m_Hub->Temperature_DisplayUnits) };
		json["alert"] = {
			{ "salt_low_ppm", m_Hub->AlertSaltLowPpm },
			{ "comms_timeout_seconds", m_Hub->AlertCommsTimeoutSeconds },
			{ "webhook_url", m_Hub->AlertWebhookUrl },
			{ "webhook_format", std::string{ Alerting::WebhookFormatName(m_Hub->AlertWebhookFormat) } },
			{ "webhook_authorization_set", !m_Hub->AlertWebhookAuthorization.empty() },
			{ "webhook_repeat_hours", m_Hub->AlertWebhookRepeatHours },
		};
		json["history"] = { { "retention_days", m_Hub->HistoryRetentionDays } };
		json["location"] = nullptr;
		if (m_Hub->Location.has_value())
		{
			json["location"] = { { "latitude", m_Hub->Location->latitude }, { "longitude", m_Hub->Location->longitude } };
		}
		json["energy"] = Energy::ToJson(m_Hub->Energy);
		json["label_overrides"] = m_Hub->LabelOverrides;
		json["aux_presence_overrides"] = m_Hub->AuxPresenceOverrides;
		json["show_aux_id_in_label"] = m_Hub->ShowAuxIdInLabel;
		json["tracy"] = nullptr;
		if (m_Hub->Tracy.has_value())
		{
			json["tracy"] = *m_Hub->Tracy;
		}
		json["matter_sensors"] = m_Hub->MatterSensors;
		json["ui"] = m_Hub->UiPreferences;
		json["spa_switch_buttons"] = m_Hub->SpaSwitchButtons;
		return json;
	}

	nlohmann::json PreferencesService::ToStoredJson() const
	{
		nlohmann::json json = ToJson();
		if (m_Hub)
		{
			json["alert"].erase("webhook_authorization_set");
			json["alert"]["webhook_authorization"] = m_Hub->AlertWebhookAuthorization;
		}
		return json;
	}

	bool PreferencesService::ApplyJson(const nlohmann::json& json, std::string& error)
	{
		std::string ignored_code;
		return ApplyJson(json, error, ignored_code);
	}

	bool PreferencesService::ApplyJson(const nlohmann::json& json, std::string& error, std::string& error_code)
	{
		return Apply(json, /*from_file=*/false, error, error_code);
	}

	bool PreferencesService::Apply(const nlohmann::json& json, bool from_file, std::string& error, std::string& error_code)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("PreferencesService::Apply", std::source_location::current());

		if (!m_Hub)
		{
			error = "preferences hub unavailable";
			error_code = "prefs_hub_unavailable";
			return false;
		}
		if (!json.is_object())
		{
			error = "preferences must be a JSON object";
			error_code = "prefs_not_object";
			return false;
		}

		// Validate into locals first so a single bad field never half-applies.
		auto units = m_Hub->Temperature_DisplayUnits;
		AlertPreferences alert{
			.salt_low_ppm = m_Hub->AlertSaltLowPpm,
			.comms_timeout_seconds = m_Hub->AlertCommsTimeoutSeconds,
			.webhook = { .url = m_Hub->AlertWebhookUrl, .format = m_Hub->AlertWebhookFormat, .authorization = m_Hub->AlertWebhookAuthorization },
			.webhook_repeat_hours = m_Hub->AlertWebhookRepeatHours
		};
		auto retention = m_Hub->HistoryRetentionDays;
		auto location = m_Hub->Location;
		auto energy = m_Hub->Energy;
		auto label_overrides = m_Hub->LabelOverrides;
		auto aux_presence_overrides = m_Hub->AuxPresenceOverrides;
		auto show_aux_id = m_Hub->ShowAuxIdInLabel;
		auto tracy = m_Hub->Tracy;
		auto matter_sensors = m_Hub->MatterSensors;
		auto ui = m_Hub->UiPreferences;
		auto spa_switch_buttons = m_Hub->SpaSwitchButtons;

		if (!ValidateTemperatureUnits(json, units, error, error_code)) { return false; }
		if (!ValidateAlert(json, from_file, alert, error, error_code)) { return false; }
		if (!ValidateHistory(json, retention, error, error_code)) { return false; }
		if (!ValidateLocation(json, location, error, error_code)) { return false; }
		if (json.contains("energy") && !Energy::ApplyJson(json["energy"], energy, error, error_code)) { return false; }
		if (!ValidateLabelOverrides(json, label_overrides, error, error_code)) { return false; }
		if (!ValidateAuxPresenceOverrides(json, aux_presence_overrides, error, error_code)) { return false; }
		if (!ValidateShowAuxId(json, show_aux_id, error, error_code)) { return false; }
		if (!ValidateTracy(json, tracy, error, error_code)) { return false; }
		if (!ValidateMatterSensors(json, matter_sensors, error, error_code)) { return false; }
		if (!ValidateUi(json, ui, error, error_code)) { return false; }
		if (!ValidateSpaSwitchButtons(json, spa_switch_buttons, error, error_code)) { return false; }

		// Commit + persist.
		const bool units_changed = (m_Hub->Temperature_DisplayUnits != units);
		m_Hub->Temperature_DisplayUnits = units;
		m_Hub->AlertSaltLowPpm = alert.salt_low_ppm;
		m_Hub->AlertCommsTimeoutSeconds = alert.comms_timeout_seconds;
		m_Hub->AlertWebhookUrl = std::move(alert.webhook.url);
		m_Hub->AlertWebhookFormat = alert.webhook.format;
		m_Hub->AlertWebhookAuthorization = std::move(alert.webhook.authorization);
		m_Hub->AlertWebhookRepeatHours = alert.webhook_repeat_hours;
		m_Hub->HistoryRetentionDays = retention;
		m_Hub->Location = location;
		const bool energy_changed = (m_Hub->Energy != energy);
		m_Hub->Energy = std::move(energy);
		m_Hub->LabelOverrides = std::move(label_overrides);
		m_Hub->AuxPresenceOverrides = std::move(aux_presence_overrides);
		m_Hub->ShowAuxIdInLabel = show_aux_id;
		const bool tracy_changed = (m_Hub->Tracy != tracy);
		m_Hub->Tracy = tracy;
		m_Hub->MatterSensors = std::move(matter_sensors);
		m_Hub->UiPreferences = std::move(ui);
		m_Hub->SpaSwitchButtons = std::move(spa_switch_buttons);

		Save();

		// After commit+persist so subscribers reading the hub see the new value.
		if (units_changed)
		{
			m_Hub->DisplayUnitsChangedSignal();
		}
		if (energy_changed)
		{
			m_Hub->EnergySettingsChangedSignal();
		}
		if (tracy_changed)
		{
			m_Hub->TracyChangedSignal();
		}

		// NOTE: this only persists aux_presence_overrides -- it does NOT reconcile the live
		// device graph (that's a protocol-specific concern PreferencesService, being part of
		// libaqualink-automate, must not reach into; libaqualink-jandy depends on this library,
		// never the reverse). Reconciliation happens in JandyController's constructor (covers
		// boot-time restore) and explicitly in WebRoute_Equipment_AuxSlot (the dedicated,
		// UI-facing route) right after a successful apply. A direct PUT to /api/preferences that
		// bypasses that route persists the override but only takes visible effect at the next
		// panel-model (re)detection or process restart.

		return true;
	}

	void PreferencesService::RecordSpaSwitchAssignment(std::uint8_t switch_number, std::uint8_t button_number, const std::string& function)
	{
		if (!m_Hub)
		{
			return;
		}

		// Record the user's REQUESTED mapping (desired state) keyed "<switch>:<button>" and persist.
		// The controller's live decoded map (DataHub) remains the source of truth; this just lets the
		// UI reflect intent and survives a restart.
		const auto key = std::format("{}:{}", switch_number, button_number);
		m_Hub->SpaSwitchButtons[key] = function;
		Save();
	}

	void PreferencesService::Load()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("PreferencesService::Load", std::source_location::current());

		if (!std::filesystem::exists(m_Settings.preferences_file))
		{
			return;
		}

		try
		{
			std::ifstream in(m_Settings.preferences_file, std::ios::binary);
			nlohmann::json json = nlohmann::json::parse(in, nullptr, /*allow_exceptions=*/true, /*ignore_comments=*/true);

			std::string error;
			std::string error_code;
			// Reuse the validating apply, but it would re-save; loading is read-only,
			// so suppress the write by temporarily clearing the path... simpler: apply
			// then accept the harmless re-write of identical content.
			if (!Apply(json, /*from_file=*/true, error, error_code))
			{
				LogWarning(Channel::Main, [&error] { return std::format("Preferences file rejected ({}); using seeded/default values", error); });
				KeepCopyOfDamagedFile(m_Settings.preferences_file);
			}
		}
		catch (const nlohmann::json::exception& ex)
		{
			// nlohmann::json::parse (malformed JSON) and the typed accessors reached
			// through ApplyJson are the only domain throwers on this path.
			LogError(Channel::Main, [&ex] { return std::format("Failed to load preferences file: {}", ex.what()); });
			KeepCopyOfDamagedFile(m_Settings.preferences_file);
		}
	}

	void PreferencesService::Save() const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("PreferencesService::Save", std::source_location::current());

		if (m_Settings.preferences_file.empty() || !m_Hub)
		{
			return;
		}

		try
		{
			// The file can hold the webhook authorization, so only the owner may read it.
			if (const auto written = Utility::WriteFileAtomically(m_Settings.preferences_file, ToStoredJson().dump(2), Utility::FileAccess::OwnerOnly); !written.has_value())
			{
				LogError(Channel::Main, [&written] { return std::format("Failed to save preferences file: {}", written.error()); });
			}
		}
		catch (const nlohmann::json::exception& ex)
		{
			// ToJson().dump() rejects e.g. invalid UTF-8 in a stored string value.
			LogError(Channel::Main, [&ex] { return std::format("Failed to save preferences file: {}", ex.what()); });
		}
	}

}
// namespace AqualinkAutomate::Preferences
