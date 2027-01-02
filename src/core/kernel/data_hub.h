#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/signals2.hpp>
#include <nlohmann/json.hpp>

#include "interfaces/ihub.h"
#include "kernel/body_of_water.h"
#include "kernel/body_of_water_ids.h"
#include "kernel/chemistry_controller_settings.h"
#include "kernel/circulation.h"
#include "kernel/equipment_validation.h"
#include "kernel/equipment_versions.h"
#include "kernel/feature_switch.h"
#include "kernel/hub_events/data_hub_config_event.h"
#include "utility/timeout_duration_string_converter.h"
#include "kernel/device_graph/device_graph.h"
#include "kernel/orp.h"
#include "kernel/onetouch_button.h"
#include "kernel/panel_activity.h"
#include "kernel/panel_clock.h"
#include "kernel/ph.h"
#include "kernel/spa_link.h"
#include "kernel/pool_configurations.h"
#include "kernel/powercenter.h"
#include "kernel/temperature.h"
#include "kernel/temperature_check_detector.h"
#include "kernel/system_boards.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/chlorinator_status.h"
#include "kernel/auxillary_devices/heater_report.h"
#include "kernel/auxillary_devices/pump_readings.h"
#include "logging/logging.h"
#include "types/units_dimensionless.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Kernel
{

	// Forward declarations for the concrete config-update event types populated
	// by the temperature/chemistry/circulation emit helpers. The full definitions
	// are only required in data_hub.cpp where the helpers are defined.
	class DataHub_ConfigEvent_Temperature;
	class DataHub_ConfigEvent_Chemistry;
	class DataHub_ConfigEvent_Circulation;
	class DataHub_ConfigEvent_ButtonStateChange;

	enum class EquipmentMode
	{
		Normal,
		Service,
		TimeOut
	};

	enum class ConfigurationSource
	{
		Auto,
		UserSpecified
	};

	class DataHub : public Interfaces::IHub
	{
	public:
		DataHub();

	//---------------------------------------------------------------------
	// UPDATES / NOTIFICATIONS / EVENTS
	//---------------------------------------------------------------------

	public:
		mutable boost::signals2::signal<void(std::shared_ptr<Kernel::DataHub_ConfigEvent>)> ConfigUpdateSignal;

		// The pool configuration or the mode of the controller changed.
		mutable boost::signals2::signal<void()> SystemStateSignal;

	public:
		// Emits a button-state-change event, de-duplicated per button. Status processors re-scrape
		// and re-publish on every poll; this only fans out when the (status, label) for a button
		// actually differs from the last published value, avoiding redundant WebSocket/MQTT churn.
		void EmitButtonStateChange(const boost::uuids::uuid& button_id, std::string_view status, std::string_view label);

		// Stores a variable-speed pump's latest readings on the device (std::nullopt when the
		// pump has stopped reporting) and fans out an event when a value differs from the last
		// stored one. Pumps report every few seconds, so an unchanged report only refreshes the
		// stored time.
		void UpdatePumpReadings(const std::shared_ptr<Kernel::AuxillaryDevice>& device, const std::optional<PumpReadings>& readings) const;

		// Stores what the heater unit at a bus address reports (std::nullopt once it has gone
		// silent) on a panel heater entry, and fans out an event when that changes the entry.
		void UpdateHeaterReport(const std::shared_ptr<Kernel::AuxillaryDevice>& device, uint8_t unit_address, const std::optional<HeaterReport>& report) const;

		// Stores what a light can do and its last values, and fans out an event when that changes.
		void UpdateLight(const std::shared_ptr<Kernel::AuxillaryDevice>& device, const LightDescription& light) const;

	//---------------------------------------------------------------------
	// EQUIPMENT CONFIGURATION
	//---------------------------------------------------------------------

	public:
		// In Service mode and in Timeout mode, the controller accepts no commands.
		Kernel::EquipmentMode Mode() const;
		void Mode(Kernel::EquipmentMode mode);

		// True while the panel operates equipment to protect it from freezing; empty until the panel
		// sends this.
		std::optional<bool> FreezeProtectionActive() const;
		void FreezeProtectionActive(bool is_active);

		// The OneTouch buttons as the panel last sent them; empty until it does. The panel sends
		// them seldom, so a state can be old.
		const std::vector<Kernel::OneTouchButton>& OneTouchButtons() const;
		void OneTouchButtons(std::vector<Kernel::OneTouchButton> buttons);

		Kernel::PoolConfigurations PoolConfiguration{ Kernel::PoolConfigurations::Unknown };
		Kernel::ConfigurationSource PoolConfigurationSource{ Kernel::ConfigurationSource::Auto };
		Kernel::SystemBoards SystemBoard{ Kernel::SystemBoards::Unknown };
		bool EmulationDisabled{ false };
		// When true, presence-gating (auto-suppress an emulated Serial Adapter or iAqualink
		// on detecting a real one) is disabled. A safety opt-out: the RSSA detection can
		// false-positive on the controller's own status push to our emulated adapter.
		bool PresenceGatingDisabled{ false };

		// Set while the app sends no commands, because its replies reach the bus too late: the length
		// of that pause. See Equipment::LateReplyGuard.
		std::optional<std::chrono::seconds> RepliesPausedFor{};

		// Expected equipment layout for the detected model (from PoolConfigurationDecoder);
		// 0 until the version page is scraped. Used to validate the discovered equipment set.
		uint8_t ExpectedAuxillaryCount{ 0 };
		uint8_t ExpectedPowerCenterCount{ 0 };

		// The remote power centers whose board answers the controller. The model does not say how many
		// there are: an RS-16 counts two power centers, and takes up to two more.
		std::array<bool, Kernel::MAX_POWER_CENTERS> AnsweringPowerCenters{};

		// The model and the boards that answer, together. The counts are 0 until the model is known. A
		// panel with one power center takes no remote ones, so there an answer changes nothing.
		bool HasPowerCenter(Kernel::PowerCenterIds power_center) const;
		uint8_t PowerCenterCount() const;    // up to the last one
		uint8_t AuxillaryCount() const;

		// Outcome of cross-checking discovered equipment against the expected layout; set once
		// the startup scrape completes (std::nullopt until then).
		std::optional<Kernel::EquipmentValidation> EquipmentValidationResult;

	//---------------------------------------------------------------------
	// EQUIPMENT STATUS
	//---------------------------------------------------------------------

		Utility::TimeoutDurationStringConverter TimeoutRemaining;

		// The last date and time that the controller sent; empty until it sends one.
		std::optional<Kernel::PanelClockReading> PanelClock{};

		// Set while the app replays a recording: the controller time is then the time of the
		// recording, and its difference to the local time has no meaning.
		bool IsReplay{ false };

		void NotePanelClock(std::chrono::local_time<std::chrono::minutes> panel_time, std::chrono::system_clock::time_point read_at = std::chrono::system_clock::now());

		// How far the controller clock is ahead of the local time (negative: behind), or nullopt
		// when this is not known.
		std::optional<std::chrono::minutes> PanelClockDifference() const;

	//---------------------------------------------------------------------
	// EQUIPMENT VERSIONS
	//---------------------------------------------------------------------

		Kernel::EquipmentVersions EquipmentVersions;

	//---------------------------------------------------------------------
	// SPA-SIDE SWITCH BUTTON ASSIGNMENTS
	//---------------------------------------------------------------------
	// The controller's spa-side switch button->function map, decoded from its config UI:
	// the iAQ "Spa Remotes" page or the OneTouch "Spa Switch" menu. Stored CONTROLLER-AGNOSTICALLY
	// (keyed by 1-based (switch, button)) so whichever controller a given system has populates the
	// same map -- the read path works for iAQ and OneTouch installs alike.

	public:
		void SetSpaSwitchAssignment(uint8_t switch_number, uint8_t button_number, std::string_view function);
		std::optional<std::string> SpaSwitchAssignment(uint8_t switch_number, uint8_t button_number) const;
		const std::map<std::pair<uint8_t, uint8_t>, std::string>& SpaSwitchAssignments() const;

	private:
		std::map<std::pair<uint8_t, uint8_t>, std::string> m_SpaSwitchAssignments;

	public:
		// The buttons of the Spa Link remote, from the OneTouch "Spa-Link" page.
		Kernel::SpaLink SpaLink;

	//---------------------------------------------------------------------
	// CIRCULATION MODES
	//---------------------------------------------------------------------

	public:
		CirculationModes CirculationMode{ CirculationModes::Pool };

		// A "Dual Equipment" panel: the pool and the spa each have a filter pump, and both can run
		// at the same time. Then CirculationMode says only if the spa pump runs.
		bool HasSeparateEquipment() const;

		// Update the decoded circulation mode and, for a dual-body system, the active
		// body that follows it. Fans out a Circulation config event to WS/MQTT consumers
		// only when the resolved state actually changes (callers may invoke it every
		// status poll). This is the single authority for live circulation-state changes.
		void SetCirculationMode(CirculationModes mode);

		// When a controller last reported the mode; nullopt while CirculationMode is still the default.
		std::optional<std::chrono::system_clock::time_point> CirculationModeReportedAt() const;

		bool SpaMode() const
		{
			using enum CirculationModes;
			return Spa == CirculationMode
				|| SpaFill == CirculationMode
				|| SpaDrain == CirculationMode;
		}

		bool InCleanMode{ false };

	//---------------------------------------------------------------------
	// HEATER COOLDOWN
	//---------------------------------------------------------------------

		// After heating, the panel keeps the water moving for some minutes when the filter pump or spa
		// mode is switched off, so that the heater cools down. Nobody can stop that.
		enum class CooldownReason : uint8_t
		{
			FilterPumpOff,
			SpaModeOff
		};

		// A recorded RS-8 Combo REV T kept its filter pump on for 9 min 49 s. A cooldown also cannot
		// start if no heater was on for this time.
		static constexpr std::chrono::minutes HEATER_COOLDOWN_LIMIT{ 15 };

		// Equipment that was switched off is still on. Starts (or extends) the cooldown, and returns
		// true, if a heater was on in the last minutes. Without one, this is not a cooldown.
		bool BeginHeaterCooldown(CooldownReason reason, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
		void EndHeaterCooldown();

		// nullopt if no cooldown is in progress.
		std::optional<CooldownReason> HeaterCooldown(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) const;

		// Only for separate equipment, where the panel shows which pump it keeps on: the pump of this
		// body was switched off, but still runs. It is a cooldown only if a heater was on before.
		void BodyPumpKeptOn(BodyOfWaterIds body, bool is_kept_on);

	private:
		bool IsAnyHeaterOn() const;
		bool IsWaterHeaterOn() const;
		void FollowSharedPump(std::chrono::steady_clock::time_point now);
		bool IsBodyPumpCooling(BodyOfWaterIds body, std::chrono::steady_clock::time_point now) const;

		struct CooldownInProgress
		{
			CooldownReason reason{ CooldownReason::FilterPumpOff };
			std::chrono::steady_clock::time_point ends_by;
			bool is_for_solar{ false };
		};
		std::optional<CooldownInProgress> m_HeaterCooldown;
		bool m_IsPoolPumpKeptOn{ false };
		bool m_IsSpaPumpKeptOn{ false };
		std::optional<std::chrono::steady_clock::time_point> m_HeaterLastOn;
		std::optional<std::chrono::steady_clock::time_point> m_WaterHeaterLastOn; // not solar heat

	public:
		// The panel also keeps the pump on when a pool or spa heater stops by itself (recorded three
		// times on that RS-8: 5 min 9 s to 5 min 13 s). Solar heat has no heater to cool, and the
		// recordings show no such time after it.
		static constexpr std::chrono::seconds COOLDOWN_AFTER_HEATING{ std::chrono::seconds{ 330 } };

		// From the option switches on the board of the panel: S1 #4 switches the cooldown off, and
		// S1 #5 (factory calibration) removes all delays.
		bool IsHeaterCooldownDisabled{ false };

	private:
		bool IsCoolingAfterHeating(std::chrono::steady_clock::time_point now) const;

		std::optional<std::chrono::steady_clock::time_point> m_LastHeating;
		bool m_IsHeating{ false };

	//---------------------------------------------------------------------
	// PANEL ACTIVITY
	//---------------------------------------------------------------------

	public:
		// What the panel does by itself at this moment.
		PanelActivities PanelActivity(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) const;

		// Follows the pump, the heaters and the mode, and publishes each new activity as a circulation
		// event. Call it at a regular interval.
		void UpdatePanelActivity(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

		// The app sent a command that starts the filter pump. The pump is thus not on because of the panel.
		void NoteFilterPumpCommandedOn(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
		// A person switched the filter pump off, in the app or at a controller of the panel. During a heater
		// cooldown the pump stops some minutes later.
		void NoteFilterPumpCommandedOff(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

		// The time of the last command of each kind. nullopt if there was none.
		std::optional<std::chrono::steady_clock::time_point> FilterPumpCommandedOnAt() const;
		std::optional<std::chrono::steady_clock::time_point> FilterPumpCommandedOffAt() const;

	private:
		TemperatureCheckDetector::PanelState TemperatureCheckState() const;
		void PublishCirculationState(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

		std::optional<std::chrono::steady_clock::time_point> m_FilterPumpCommandedOnAt;
		std::optional<std::chrono::steady_clock::time_point> m_FilterPumpCommandedOffAt;
		TemperatureCheckDetector m_TemperatureCheck;
		PanelActivities m_PublishedActivity{ PanelActivities::NoActivity };
		bool m_PublishedHeaterCooldown{ false };

	public:

	//---------------------------------------------------------------------
	// BODIES OF WATER
	//---------------------------------------------------------------------

		// single_body_kind selects which body a SingleBody configuration creates: Pool (default)
		// or Spa. Pool-only and spa-only installs are indistinguishable on the wire (single body,
		// single equipment - set by the Power Center DIP switches), so a spa-only install can only
		// be signalled by the user via --pool-configuration spa-only. Auto-detect and cache-restore
		// cannot tell them apart and therefore always default to Pool. Ignored for DualBody configs.
		void ApplyPoolConfiguration(PoolConfigurations config, ConfigurationSource source = ConfigurationSource::UserSpecified, BodyOfWaterIds single_body_kind = BodyOfWaterIds::Pool);
		void AddBody(BodyOfWater body);
		std::optional<std::reference_wrapper<BodyOfWater>> GetBody(BodyOfWaterIds id);
		std::optional<std::reference_wrapper<const BodyOfWater>> GetBody(BodyOfWaterIds id) const;
		std::optional<std::reference_wrapper<BodyOfWater>> ActiveBody();
		const std::vector<BodyOfWater>& Bodies() const;

	private:
		std::vector<BodyOfWater> m_Bodies;

	//---------------------------------------------------------------------
	// TEMPERATURES
	//---------------------------------------------------------------------

	public:
		std::optional<Kernel::Temperature> AirTemp() const;
		std::optional<Kernel::Temperature> PoolTemp() const;
		std::optional<Kernel::Temperature> SpaTemp() const;
		std::optional<Kernel::Temperature> PoolTempSetpoint() const;
		// Only a panel with one body of water has a second set point. Others report old values for it.
		bool HasSecondPoolSetpoint() const;
		std::optional<Kernel::Temperature> PoolTempSetpoint2() const;
		std::optional<bool> PoolHeater2Enabled() const;
		std::optional<Kernel::Temperature> SpaTempSetpoint() const;
		std::optional<Kernel::Temperature> FreezeProtectPoint() const;
		Kernel::TemperatureUnits SystemTemperatureUnits() const;

		// False until the panel shows its unit. Until then, SystemTemperatureUnits() is only the
		// default, and a setpoint in the wrong unit can heat the water much too far.
		bool IsSystemTemperatureUnitKnown() const;

		// Wall-clock time each temperature channel was last written from the wire (nullopt until
		// first set). The controller only reports temperatures while the filter pump runs, and for
		// a combo system only for the active body, so a cached value can persist long after it
		// stopped being refreshed - the timestamp lets consumers detect that.
		std::optional<std::chrono::system_clock::time_point> AirTempUpdatedAt() const;
		std::optional<std::chrono::system_clock::time_point> PoolTempUpdatedAt() const;
		std::optional<std::chrono::system_clock::time_point> SpaTempUpdatedAt() const;
		std::optional<std::chrono::system_clock::time_point> PoolTempSetpointUpdatedAt() const;
		std::optional<std::chrono::system_clock::time_point> SpaTempSetpointUpdatedAt() const;
		std::optional<std::chrono::system_clock::time_point> FreezeProtectPointUpdatedAt() const;
		std::optional<std::chrono::system_clock::time_point> PoolTempSetpoint2UpdatedAt() const;

		// True when a live temperature is older than TemperatureStalenessThreshold (pure age; a
		// never-set/null temperature is not "stale").
		bool AirTempIsStale() const;
		bool PoolTempIsStale() const;
		bool SpaTempIsStale() const;

		// The current temperature to REPORT for a body, accounting for the combo-system reality
		// that the controller only meaningfully reports the ACTIVE body's temperature: a dual-body
		// system keeps broadcasting a junk value (e.g. ~1C) for the inactive body, so we surface an
		// inactive body's current temp as unavailable (nullopt) rather than a misleading number.
		// For a body that doesn't exist, or the (always-active) single body, returns its temp as-is.
		std::optional<Kernel::Temperature> CurrentTempForReporting(Kernel::BodyOfWaterIds body_id) const;

		// Age beyond which a temperature is considered stale (see *IsStale()). Set at startup from
		// --temperature-staleness-threshold; default 10 minutes.
		std::chrono::seconds TemperatureStalenessThreshold{ std::chrono::seconds(600) };

		void AirTemp(const Kernel::Temperature& air_temp);
		void PoolTemp(const Kernel::Temperature& pool_temp);
		void SpaTemp(const Kernel::Temperature& spa_temp);
		void PoolTempSetpoint(const Kernel::Temperature& pool_temp_setpoint);
		void PoolTempSetpoint2(const Kernel::Temperature& pool_temp_setpoint_2);
		void PoolHeater2Enabled(bool pool_heater_2_enabled);
		void SpaTempSetpoint(const Kernel::Temperature& spa_temp_setpoint);
		void FreezeProtectPoint(const Kernel::Temperature& freeze_protect_point);
		void SystemTemperatureUnits(Kernel::TemperatureUnits units);

	private:
		std::optional<Kernel::Temperature> m_AirTemp;
		std::optional<Kernel::Temperature> m_PoolTemp;
		std::optional<Kernel::Temperature> m_SpaTemp;
		std::optional<Kernel::Temperature> m_PoolTempSetpoint;
		// Second pool setpoint -- POOLSP2, the panel's "TEMP2" maintenance (low) temperature. Only
		// present on single-body (Pool-Only/Spa-Only) systems, where TEMP1 (m_PoolTempSetpoint) is
		// the priority temperature and TEMP2 is a lower maintenance setpoint for the same body.
		std::optional<Kernel::Temperature> m_PoolTempSetpoint2;
		// Whether the panel's "TEMP2" maintenance heating (POOLHT2) is enabled. CAPTURE-GATED: the
		// underlying wire byte encoding is documented (boolean enable) but not yet live-validated.
		std::optional<bool> m_PoolHeater2Enabled;
		std::optional<Kernel::Temperature> m_SpaTempSetpoint;
		std::optional<Kernel::Temperature> m_FreezeProtectPoint;
		Kernel::TemperatureUnits m_SystemTemperatureUnits{ Kernel::TemperatureUnits::Fahrenheit };
		bool m_IsSystemTemperatureUnitKnown{ false };

		std::optional<std::chrono::system_clock::time_point> m_AirTempUpdatedAt;
		std::optional<std::chrono::system_clock::time_point> m_PoolTempUpdatedAt;
		std::optional<std::chrono::system_clock::time_point> m_SpaTempUpdatedAt;
		std::optional<std::chrono::system_clock::time_point> m_PoolTempSetpointUpdatedAt;
		std::optional<std::chrono::system_clock::time_point> m_SpaTempSetpointUpdatedAt;
		std::optional<std::chrono::system_clock::time_point> m_FreezeProtectPointUpdatedAt;
		std::optional<std::chrono::system_clock::time_point> m_PoolTempSetpoint2UpdatedAt;

		// Shared staleness test: a value is stale only if it has been set and exceeds the threshold.
		bool IsStale(const std::optional<std::chrono::system_clock::time_point>& updated_at) const;

	//---------------------------------------------------------------------
	// CHEMISTRY
	//---------------------------------------------------------------------
		 
	public:
		Kernel::ORP ORP() const;
		Kernel::pH pH() const;
		ppm_quantity SaltLevel() const;
		const std::optional<ChemistryControllerSettings>& ChemistryController() const;

		// The settings that the controller sent last, also from before a restart of the app. The panel
		// asks for them only when the controller connects, so the device shows these (as cached) when
		// the controller replies again.
		const std::optional<ChemistryControllerSettings>& LastKnownChemistryController() const;
		void RestoreChemistryController(const ChemistryControllerSettings& settings);

		void ORP(const Kernel::ORP& orp);
		void pH(const Kernel::pH& pH);
		void SaltLevel(const ppm_quantity& salt_level_in_ppm);
		void ChemistryController(const std::optional<ChemistryControllerSettings>& settings);

	private:
		Kernel::ORP m_ORP{ 0.0f };
		Kernel::pH m_pH{ 0.0f };
		ppm_quantity m_SaltLevel{ 0 };
		std::optional<ChemistryControllerSettings> m_ChemistryController{ std::nullopt };
		std::optional<ChemistryControllerSettings> m_LastKnownChemistryController{ std::nullopt };

	//---------------------------------------------------------------------
	// DEVICES GRAPH
	//---------------------------------------------------------------------

	public:
		DevicesGraph Devices{};

	public:
		std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> DevicesOfType(AuxillaryTraitsTypes::AuxillaryTypes type) const;
		std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> Auxillaries() const;
		std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> Chlorinators() const;
		std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> Heaters() const;
		std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> Lights() const;
		std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> Pumps() const;
		std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> FilterPumps() const;

		// Count / existence predicates that avoid materialising a vector for the
		// common size() / empty() checks on the status hot path.
		uint32_t CountOfType(AuxillaryTraitsTypes::AuxillaryTypes type) const;
		bool HasAnyOfType(AuxillaryTraitsTypes::AuxillaryTypes type) const;
		uint32_t CountFilterPumps() const;
		bool HasAnyFilterPumps() const;

		[[deprecated("Use FilterPumps() instead; that returns a collection of pumps as there might be more than one")]]
		std::optional<std::shared_ptr<Kernel::AuxillaryDevice>> FilterPump();

		// FilterPumps() keys on PumpTypeTrait, but a device that came from the equipment cache
		// (which persisted only id/label/type/body) or from a path that only knows its label is a
		// Pump named "Filter Pump" with NO PumpTypeTrait. FilterPumps() cannot see it, so the
		// status handlers conclude "no pump", build a replacement, and DevicesGraph::Add rejects
		// it as equal (same type + label) -- leaving the pump's status unset forever. This marks
		// such a device as the filter circulation pump so it is found and updated instead.
		// Idempotent; returns how many devices were adopted.
		//
		// On a panel with separate equipment, "Pool Pump" and "Spa Pump" are the filter pumps.
		std::size_t AdoptUntypedFilterPumps();

		// The filter pump of one body, on a panel with separate equipment. Null when not known.
		std::shared_ptr<Kernel::AuxillaryDevice> BodyPump(BodyOfWaterIds body) const;

		// nullopt when the app does not know the pump of this body, or its state.
		std::optional<bool> IsBodyPumpRunning(BodyOfWaterIds body) const;

		// On a panel with separate equipment, the pumps show which bodies are active. Call this after
		// a change of their states. No effect on other panels.
		void UpdateActiveBodiesFromPumps();

		// Is any discovered filter pump running? nullopt when none has been discovered yet, so a
		// caller can tell "no pump running" from "we do not know about a pump".
		std::optional<bool> AnyFilterPumpRunning() const;

		// ---- Chlorinator derived values -------------------------------------------------
		// Shared by every consumer (web, MQTT, Home Assistant) so they cannot disagree about
		// what the same cell is doing.

		// The configured output target for whichever body is currently ACTIVE, falling back to
		// the other body's value and finally to the last-known generating %. Distinct from the
		// instantaneous output, which is 0 whenever the cell is idle.
		std::optional<uint8_t> ChlorinatorResolvedSetpoint(const AuxillaryDevice& chlorinator) const;

		// The configured (scraped or written-through) target for the currently active body, with
		// NO fallback to the passive last-generating %. That fallback is derived from the live
		// 0x11 frame, so using it to ask "does the wire agree with the setpoint?" is circular.
		// nullopt until a scrape (or a command) has established a configured value.
		std::optional<uint8_t> ChlorinatorConfiguredSetpoint(const AuxillaryDevice& chlorinator) const;

		// ---- Stale-setpoint refresh hand-off ---------------------------------------------------
		// The device that sees the 0x11 wire frames (AquariteDevice) notices the panel is
		// commanding something the dashboard's configured target does not explain, and asks for
		// an immediate Set AquaPure re-scrape; the OneTouch that can actually walk the menu
		// consumes the request. One-shot, single-threaded cooperative model, so a plain flag.
		void RequestChlorinatorSetpointRefresh();
		bool ConsumeChlorinatorSetpointRefreshRequest(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

		// This app just queued a setpoint command: until the panel has applied it (a menu walk
		// takes 10-20 s) a wire/configured difference is expected, not staleness.
		void NoteChlorinatorSetpointCommand();
		bool ChlorinatorSetpointCommandWithin(std::chrono::seconds window) const;

		// ---- Menu work and Serial Adapter queries ----------------------------------------------
		// The controller can take a late reply as the answer of the address that it polls next. A
		// Serial Adapter query ends in 0x05, which is the OneTouch key "line down": in the wrong
		// slot, it moves the cursor, and the app's next Select then acts on the wrong row. The delay
		// can be outside the app (serial converter, network), so the app cannot see it.
		//
		// Thus the two emulated devices take turns. The OneTouch asks for the bus on each poll while
		// it uses the menu, and presses no key until the last query is this old. The Serial Adapter
		// sends no queries until the last request is this old, which also covers a last Back key.
		using MenuClock = std::chrono::steady_clock;
		static constexpr std::chrono::milliseconds MENU_QUIET_PERIOD{ 2000 };

		void NoteMenuInUse(MenuClock::time_point now = MenuClock::now()) { m_MenuLastUsedAt = now; }
		bool IsMenuInUse(MenuClock::time_point now = MenuClock::now()) const { return m_MenuLastUsedAt.has_value() && ((now - m_MenuLastUsedAt.value()) < MENU_QUIET_PERIOD); }

		void NoteAdapterQuery(MenuClock::time_point now = MenuClock::now()) { m_AdapterLastQueryAt = now; }
		bool IsAdapterQuiet(MenuClock::time_point now = MenuClock::now()) const { return !m_AdapterLastQueryAt.has_value() || ((now - m_AdapterLastQueryAt.value()) >= MENU_QUIET_PERIOD); }

		// While the controller is in service mode or timeout mode, the Serial Adapter asks for the
		// mode this often, also if the routine queries are off.
		static constexpr std::chrono::milliseconds MODE_QUERY_PERIOD{ 1000 };

		void NoteModeQuery(MenuClock::time_point now = MenuClock::now()) { m_LastModeQueryAt = now; }
		bool IsModeQueryDue(MenuClock::time_point now = MenuClock::now()) const { return (Kernel::EquipmentMode::Normal != m_Mode) && !IsMenuInUse(now) && (!m_LastModeQueryAt.has_value() || ((now - m_LastModeQueryAt.value()) >= MODE_QUERY_PERIOD)); }

		// ---- Routine Serial Adapter queries on a network link ------------------------------------
		// Each routine query is a reply that can count as a button at a different address if it
		// is late. On a network serial link, the adapter thus sends none while an iAqualink (a
		// real one or ours) reports the same values. It reports them approximately every 18
		// seconds, but a gap of 100 seconds is possible.
		static constexpr std::chrono::seconds IAQUALINK_STATUS_PERIOD{ 120 };
		bool AdapterQueriesLimited{ false };

		// If no iAqualink reports, but a OneTouch gets its polls, the lights of the Serial Adapter and
		// the OneTouch screens show most of the values. The adapter then asks only this often. A real
		// iAqualink can stop its reports for a long time, for example after service mode.
		static constexpr std::chrono::seconds SLOW_QUERY_PERIOD{ 10 };
		bool IsSlowQueryDue(MenuClock::time_point now = MenuClock::now()) const { return !m_AdapterLastQueryAt.has_value() || ((now - m_AdapterLastQueryAt.value()) >= SLOW_QUERY_PERIOD); }

		// What the person selected for each feature that depends on the revision of the panel. Ask
		// Jandy::Startup::IsFeatureOn(), which also looks at the revision.
		PanelFeatureSwitches PanelFeatures{};

		// True after a real iAqualink answered on the bus, for as long as the app operates. Some panel
		// features take its status pages, so they do not turn on by themselves beside it.
		bool HasRealIAqualink{ false };

		// True if the app controls the pool through a network serial link.
		bool IsNetworkLink{ false };

		void NoteIAqualinkStatus(MenuClock::time_point now = MenuClock::now()) { m_IAqualinkLastStatusAt = now; }
		bool IsIAqualinkReporting(MenuClock::time_point now = MenuClock::now()) const { return m_IAqualinkLastStatusAt.has_value() && ((now - m_IAqualinkLastStatusAt.value()) < IAQUALINK_STATUS_PERIOD); }

		// In service mode, the panel shows the service page to the iAqualink and sends it no status.
		// After a quick change to service mode and back, a REV T panel can stay like this for hours,
		// although it is in Auto. It shows the page again approximately every 42 seconds.
		static constexpr std::chrono::seconds IAQUALINK_SERVICE_PAGE_PERIOD{ 120 };

		void NoteIAqualinkServicePage(MenuClock::time_point now = MenuClock::now()) { m_IAqualinkLastServicePageAt = now; }

		// True if the panel is not in service mode, but still shows the service page to the iAqualink.
		// It is also true for a short time after each end of service mode, until the next status.
		bool IsIAqualinkStuckInService(MenuClock::time_point now = MenuClock::now()) const
		{
			return (Kernel::EquipmentMode::Normal == m_Mode)
				&& m_IAqualinkLastServicePageAt.has_value()
				&& ((now - m_IAqualinkLastServicePageAt.value()) < IAQUALINK_SERVICE_PAGE_PERIOD)
				&& (!m_IAqualinkLastStatusAt.has_value() || (m_IAqualinkLastStatusAt.value() < m_IAqualinkLastServicePageAt.value()));
		}

		// The iAqualink status has no operating mode. Without the queries, only the screen of a
		// OneTouch (a real one or ours) shows that somebody put the controller in service mode, or
		// that they are finished. Thus the adapter also asks if no OneTouch gets a poll.
		static constexpr std::chrono::seconds ONETOUCH_POLL_PERIOD{ 120 };

		void NoteOneTouchPoll(MenuClock::time_point now = MenuClock::now()) { m_OneTouchLastPollAt = now; }
		bool IsOneTouchPolled(MenuClock::time_point now = MenuClock::now()) const { return m_OneTouchLastPollAt.has_value() && ((now - m_OneTouchLastPollAt.value()) < ONETOUCH_POLL_PERIOD); }

	private:
		std::optional<MenuClock::time_point> m_IAqualinkLastStatusAt{};
		std::optional<MenuClock::time_point> m_IAqualinkLastServicePageAt{};
		std::optional<MenuClock::time_point> m_OneTouchLastPollAt{};
		std::optional<MenuClock::time_point> m_MenuLastUsedAt{};
		std::optional<MenuClock::time_point> m_LastModeQueryAt{};
		std::optional<MenuClock::time_point> m_AdapterLastQueryAt{};

	public:
		// ---- Cached ("last known") configured targets ------------------------------------------
		// The configured Pool/Spa % can only be learned by scraping a menu page, so after a restart
		// there is nothing truthful to show until the startup crawl has walked there. The equipment
		// cache therefore persists the last known targets and restores them on start - but a
		// restored value is only what the panel held when the app last ran, and it may have been
		// changed since (at the panel, in iAqualink). Each body is flagged "cached" from the restore
		// until a live scrape or an explicit command re-establishes it; the flag travels with the
		// chlorinator snapshot (`setpoints_cached`) so every client can say so rather than present
		// it as live.
		void MarkChlorinatorSetpointCached(BodyOfWaterIds body);
		void ConfirmChlorinatorSetpoint(BodyOfWaterIds body);
		bool ChlorinatorSetpointsCached() const;

		// The configured target as last READ FROM THE PANEL. The setpoint traits cannot serve as
		// proof that the panel took a new target, because a queued command writes them at once.
		void NoteChlorinatorSetpointReported(BodyOfWaterIds body, uint8_t percentage);
		bool ChlorinatorSetpointReportedSince(BodyOfWaterIds body, uint8_t percentage, std::chrono::system_clock::time_point since) const;

		// The panel can still report the previous target for some seconds after a command: the page of
		// the setting opens with it, and a different menu can be drawn with it. ShowReported...() keeps
		// such a report as evidence, but the clients continue to see the target of the command. After
		// CHLORINATOR_COMMAND_SETTLE_TIME, the panel is right in each case.
		static constexpr std::chrono::seconds CHLORINATOR_COMMAND_SETTLE_TIME{ 30 };
		using SetpointClock = std::chrono::steady_clock;
		void ExpectChlorinatorSetpoint(BodyOfWaterIds body, uint8_t percentage, SetpointClock::time_point now = SetpointClock::now());
		void ForgetExpectedChlorinatorSetpoint(BodyOfWaterIds body, uint8_t percentage);
		void ShowReportedChlorinatorSetpoint(BodyOfWaterIds body, uint8_t percentage, SetpointClock::time_point now = SetpointClock::now());

		// Why the cell is (or is not) producing right now -- "0%" alone cannot distinguish a
		// chlorinator that is switched off from one that is simply waiting for the filter pump.
		ChlorinatorGeneratingReason ResolveChlorinatorGeneratingReason(const AuxillaryDevice& chlorinator) const;

		// The chlorinator as clients see it (generating %, health, configured pool/spa/headline
		// setpoints, reason). A JSON null when no chlorinator has been discovered. The ONE
		// builder behind the REST payload and the pushed event, so they cannot disagree.
		nlohmann::json ChlorinatorSnapshot() const;

		// The chlorinator's state lives in per-device traits that many writers set directly (the
		// AquaRite wire path, the menu scrape, the command write-through), none of which
		// announces a change. This is the single change-guarded publish point: it snapshots the
		// state and, only when that differs from what clients were last told, emits one
		// chemistry event carrying it -- so the web UI (WebSocket) and MQTT/Home Assistant
		// (which re-publishes on any config event) see it without a REST re-fetch. Cheap enough
		// to call every second. Returns true when an event was emitted.
		bool PublishChlorinatorStateIfChanged();

	private:
		// What the last chlorinator event told clients; nullopt until the first observation.
		std::optional<nlohmann::json> m_LastPublishedChlorinator;

		bool m_ChlorinatorSetpointRefreshRequested{ false };
		bool m_ChlorinatorPoolSetpointCached{ false };
		bool m_ChlorinatorSpaSetpointCached{ false };
		std::optional<std::chrono::steady_clock::time_point> m_LastChlorinatorSetpointCommand;

		struct ExpectedChlorinatorSetpoint
		{
			uint8_t percentage{ 0 };
			SetpointClock::time_point until;
			bool is_old_value_reported{ false };   // the last report was not this target
		};
		std::map<BodyOfWaterIds, ExpectedChlorinatorSetpoint> m_ExpectedChlorinatorSetpoints;

		struct ReportedChlorinatorSetpoint
		{
			uint8_t percentage{ 0 };
			std::chrono::system_clock::time_point at;
		};
		std::map<BodyOfWaterIds, ReportedChlorinatorSetpoint> m_ReportedChlorinatorSetpoints;

		std::optional<std::chrono::system_clock::time_point> m_CirculationModeReportedAt;

	//---------------------------------------------------------------------
	// CONFIG-UPDATE EVENT EMITTERS
	//---------------------------------------------------------------------

	private:
		void EmitTemperatureEvent(const std::function<void(DataHub_ConfigEvent_Temperature&)>& populate) const;
		void EmitChemistryEvent(const std::function<void(DataHub_ConfigEvent_Chemistry&)>& populate) const;
		void EmitCirculationEvent(const std::function<void(DataHub_ConfigEvent_Circulation&)>& populate) const;

	private:
		Kernel::EquipmentMode m_Mode{ Kernel::EquipmentMode::Normal };
		std::optional<bool> m_FreezeProtectionActive{};
		std::vector<Kernel::OneTouchButton> m_OneTouchButtons{};

	private:
		void AddBodiesOfConfiguration(PoolConfigurations config, BodyOfWaterIds single_body_kind);

	private:
		// Last published (status, label) per button id, used to de-duplicate button-state changes.
		std::map<boost::uuids::uuid, std::pair<std::string, std::string>> m_LastButtonState;

	};

}
// namespace AqualinkAutomate::Equipment
