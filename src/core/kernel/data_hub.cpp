#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/hub_events/data_hub_config_event_button_state_change.h"
#include "kernel/hub_events/data_hub_config_event_chemistry.h"
#include "kernel/hub_events/data_hub_config_event_circulation.h"
#include "kernel/hub_events/data_hub_config_event_heater_report.h"
#include "kernel/hub_events/data_hub_config_event_light.h"
#include "kernel/hub_events/data_hub_config_event_pump_readings.h"
#include "kernel/hub_events/data_hub_config_event_temperature.h"
#include "kernel/hub_events/equipment_hub_system_event_status_change.h"
#include "platform/safe_ctime.h"
#include "profiling/factories/profiler_factory.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "utility/case_insensitive_comparision.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <format>
#include <utility>
#include <magic_enum/magic_enum.hpp>
#include <source_location>

namespace AqualinkAutomate::Kernel
{
	
	namespace
	{
		// A nullopt current value (never set) counts as a change so the first reading always emits;
		// otherwise defer to Temperature::operator==.
		bool TemperatureChanged(const std::optional<Kernel::Temperature>& current, const Kernel::Temperature& next)
		{
			return !current.has_value() || (*current != next);
		}
	}

	DataHub::DataHub() = default;

	void DataHub::EmitTemperatureEvent(const std::function<void(DataHub_ConfigEvent_Temperature&)>& populate) const
	{
		m_ThreadChecker.Check();
		// Zone the synchronous signals2 fan-out: this measures the cost of every
		// registered listener (WebSocket push, MQTT publish, etc.) reacting to a
		// temperature update.
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("DataHub::EmitTemperatureEvent", std::source_location::current());

		// Signal that a temperature update has occurred.
		auto update_event = std::make_shared<DataHub_ConfigEvent_Temperature>();
		populate(*update_event);
		ConfigUpdateSignal(update_event);
	}

	void DataHub::EmitChemistryEvent(const std::function<void(DataHub_ConfigEvent_Chemistry&)>& populate) const
	{
		m_ThreadChecker.Check();
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("DataHub::EmitChemistryEvent", std::source_location::current());

		// Signal that a chemistry update has occurred.
		auto update_event = std::make_shared<DataHub_ConfigEvent_Chemistry>();
		populate(*update_event);
		ConfigUpdateSignal(update_event);
	}

	void DataHub::EmitCirculationEvent(const std::function<void(DataHub_ConfigEvent_Circulation&)>& populate) const
	{
		m_ThreadChecker.Check();
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("DataHub::EmitCirculationEvent", std::source_location::current());

		// Signal that a circulation (mode / active-body) update has occurred.
		auto update_event = std::make_shared<DataHub_ConfigEvent_Circulation>();
		populate(*update_event);
		ConfigUpdateSignal(update_event);
	}

	void DataHub::NotePanelClock(std::chrono::local_time<std::chrono::minutes> panel_time, std::chrono::system_clock::time_point read_at)
	{
		const auto local_time = ToLocalMinute(read_at);
		if (!local_time.has_value())
		{
			return;
		}

		PanelClock = PanelClockReading{
			.PanelTime = panel_time,
			.LocalTime = local_time.value(),
			.ReadAt = read_at
		};
	}

	std::optional<std::chrono::minutes> DataHub::PanelClockDifference() const
	{
		if (IsReplay || !PanelClock.has_value())
		{
			return std::nullopt;
		}

		return PanelClock->Difference();
	}

	void DataHub::EmitButtonStateChange(const boost::uuids::uuid& button_id, std::string_view status, std::string_view label)
	{
		m_ThreadChecker.Check();
		// Status processors re-scrape and re-publish on every poll; only fan out a button-state
		// change when this button's (status, label) actually differs from the last published value.
		auto entry = std::make_pair(std::string{ status }, std::string{ label });

		if (auto it = m_LastButtonState.find(button_id); it != m_LastButtonState.end() && it->second == entry)
		{
			return;
		}

		m_LastButtonState[button_id] = std::move(entry);

		auto update_event = std::make_shared<DataHub_ConfigEvent_ButtonStateChange>(button_id, status, label);
		ConfigUpdateSignal(update_event);
	}

	void DataHub::UpdatePumpReadings(const std::shared_ptr<Kernel::AuxillaryDevice>& device, const std::optional<PumpReadings>& readings) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("DataHub::UpdatePumpReadings", std::source_location::current());

		if (nullptr == device)
		{
			return;
		}

		const auto previous = device->AuxillaryTraits.TryGet(AuxillaryTraitsTypes::PumpReadingsTrait{});

		if (readings.has_value())
		{
			device->AuxillaryTraits.Set(AuxillaryTraitsTypes::PumpReadingsTrait{}, readings.value());
		}
		else
		{
			device->AuxillaryTraits.Remove(AuxillaryTraitsTypes::PumpReadingsTrait{});
		}

		const bool changed = (previous.has_value() != readings.has_value())
			|| (previous.has_value() && !previous->HasSameValues(readings.value()));

		if (changed)
		{
			const std::string label = device->AuxillaryTraits.TryGet(AuxillaryTraitsTypes::LabelTrait{}).value_or(std::string{});
			ConfigUpdateSignal(std::make_shared<DataHub_ConfigEvent_PumpReadings>(device->Id(), label, readings));
		}
	}

	void DataHub::UpdateHeaterReport(const std::shared_ptr<Kernel::AuxillaryDevice>& device, uint8_t unit_address, const std::optional<HeaterReport>& report) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("DataHub::UpdateHeaterReport", std::source_location::current());

		if (nullptr == device)
		{
			return;
		}

		auto reports = device->AuxillaryTraits.TryGet(AuxillaryTraitsTypes::HeaterReportsTrait{}).value_or(HeaterReports{});

		if (const auto it = reports.find(unit_address); reports.end() == it)
		{
			if (!report.has_value())
			{
				// This entry never carried a report from the unit, so there is nothing to clear.
				return;
			}
		}
		else if (it->second == report)
		{
			return;
		}

		reports[unit_address] = report;
		device->AuxillaryTraits.Set(AuxillaryTraitsTypes::HeaterReportsTrait{}, reports);

		const std::string label = device->AuxillaryTraits.TryGet(AuxillaryTraitsTypes::LabelTrait{}).value_or(std::string{});
		ConfigUpdateSignal(std::make_shared<DataHub_ConfigEvent_HeaterReport>(device->Id(), label, reports));
	}

	void DataHub::UpdateLight(const std::shared_ptr<Kernel::AuxillaryDevice>& device, const LightDescription& light) const
	{
		if ((nullptr == device) || (device->AuxillaryTraits.TryGet(AuxillaryTraitsTypes::LightDescriptionTrait{}) == light))
		{
			return;
		}

		device->AuxillaryTraits.Set(AuxillaryTraitsTypes::LightDescriptionTrait{}, light);

		const std::string label = device->AuxillaryTraits.TryGet(AuxillaryTraitsTypes::LabelTrait{}).value_or(std::string{});
		ConfigUpdateSignal(std::make_shared<DataHub_ConfigEvent_Light>(device->Id(), label, light));
	}

	void DataHub::SetCirculationMode(CirculationModes mode)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("DataHub::SetCirculationMode", std::source_location::current());

		m_ThreadChecker.Check();
		const bool spa_active = (CirculationModes::Spa == mode
			|| CirculationModes::SpaFill == mode
			|| CirculationModes::SpaDrain == mode);

		auto pool = GetBody(BodyOfWaterIds::Pool);
		auto spa = GetBody(BodyOfWaterIds::Spa);

		// Capture the pre-update resolved state so the event is only fanned out on a real
		// change (callers may invoke this every status poll).
		const auto prev_mode = CirculationMode;
		const bool prev_pool_active = pool ? pool->get().IsActive() : false;
		const bool prev_spa_active = spa ? spa->get().IsActive() : false;

		CirculationMode = mode;
		m_CirculationModeReportedAt = std::chrono::system_clock::now();

		// In a dual-body system the active body follows the circulation mode. Single-body
		// installs have a fixed active body (set at configuration) and are left untouched.
		if (pool && spa)
		{
			pool->get().IsActive(HasSeparateEquipment() ? IsBodyPumpRunning(BodyOfWaterIds::Pool).value_or(true) : !spa_active);
			spa->get().IsActive(spa_active);
		}

		if (const bool changed = (prev_mode != CirculationMode)
			|| (pool && prev_pool_active != pool->get().IsActive())
			|| (spa && prev_spa_active != spa->get().IsActive()); !changed)
		{
			return;
		}

		PublishCirculationState();
	}

	bool DataHub::HasSeparateEquipment() const
	{
		return PoolConfigurations::DualBody_DualEquipment == PoolConfiguration;
	}

	void DataHub::UpdateActiveBodiesFromPumps()
	{
		if (!HasSeparateEquipment())
		{
			return;
		}

		const bool is_spa_on = IsBodyPumpRunning(BodyOfWaterIds::Spa).value_or(SpaMode());
		SetCirculationMode(is_spa_on ? CirculationModes::Spa : CirculationModes::Pool);
	}

	void DataHub::PublishCirculationState(std::chrono::steady_clock::time_point now)
	{
		m_PublishedActivity = PanelActivity(now);
		m_PublishedHeaterCooldown = HeaterCooldown(now).has_value();
		EmitCirculationEvent([this](DataHub_ConfigEvent_Circulation& update_event)
			{
				update_event.Mode(CirculationMode);
				update_event.HeaterCooldown(m_PublishedHeaterCooldown);
				update_event.Activity(m_PublishedActivity);
				for (const auto& body : m_Bodies)
				{
					update_event.AddBody(body.Id(), body.IsActive());
				}
			});
	}

	std::optional<std::chrono::system_clock::time_point> DataHub::CirculationModeReportedAt() const
	{
		return m_CirculationModeReportedAt;
	}

	bool DataHub::IsAnyHeaterOn() const
	{
		return std::ranges::any_of(Heaters(), [](const auto& heater) { return true == AuxillaryTraitsTypes::ReportedOnState(*heater); });
	}

	bool DataHub::IsWaterHeaterOn() const
	{
		return std::ranges::any_of(Heaters(), [](const auto& heater)
			{
				using namespace AuxillaryTraitsTypes;
				return (BodyOfWaterIds::Shared != heater->AuxillaryTraits.TryGet(BodyOfWaterTrait{})) && (true == ReportedOnState(*heater));
			});
	}

	bool DataHub::BeginHeaterCooldown(CooldownReason reason, std::chrono::steady_clock::time_point now)
	{
		m_ThreadChecker.Check();
		if (HasSeparateEquipment())
		{
			return IsBodyPumpCooling((CooldownReason::SpaModeOff == reason) ? BodyOfWaterIds::Spa : BodyOfWaterIds::Pool, now);
		}

		const bool heater_was_on = IsAnyHeaterOn() || (m_HeaterLastOn.has_value() && ((now - m_HeaterLastOn.value()) < HEATER_COOLDOWN_LIMIT));
		if (!heater_was_on)
		{
			return false;
		}

		const bool water_heater_was_on = IsWaterHeaterOn() || (m_WaterHeaterLastOn.has_value() && ((now - m_WaterHeaterLastOn.value()) < HEATER_COOLDOWN_LIMIT));
		m_HeaterCooldown = CooldownInProgress{ .reason = reason, .ends_by = now + HEATER_COOLDOWN_LIMIT, .is_for_solar = !water_heater_was_on };
		return HeaterCooldown(now).has_value();
	}

	void DataHub::EndHeaterCooldown()
	{
		m_ThreadChecker.Check();
		m_HeaterCooldown.reset();
	}

	void DataHub::BodyPumpKeptOn(BodyOfWaterIds body, bool is_kept_on)
	{
		m_ThreadChecker.Check();
		((BodyOfWaterIds::Spa == body) ? m_IsSpaPumpKeptOn : m_IsPoolPumpKeptOn) = is_kept_on;
	}

	bool DataHub::IsBodyPumpCooling(BodyOfWaterIds body, std::chrono::steady_clock::time_point now) const
	{
		const bool is_kept_on = (BodyOfWaterIds::Spa == body) ? m_IsSpaPumpKeptOn : m_IsPoolPumpKeptOn;
		return is_kept_on
			&& m_WaterHeaterLastOn.has_value()
			&& ((now - m_WaterHeaterLastOn.value()) < HEATER_COOLDOWN_LIMIT)
			&& (true == IsBodyPumpRunning(body));
	}

	std::optional<DataHub::CooldownReason> DataHub::HeaterCooldown(std::chrono::steady_clock::time_point now) const
	{
		m_ThreadChecker.Check();
		if (HasSeparateEquipment())
		{
			if (IsBodyPumpCooling(BodyOfWaterIds::Spa, now))
			{
				return CooldownReason::SpaModeOff;
			}
			return IsBodyPumpCooling(BodyOfWaterIds::Pool, now) ? std::make_optional(CooldownReason::FilterPumpOff) : std::nullopt;
		}

		if (!m_HeaterCooldown.has_value() || (now >= m_HeaterCooldown->ends_by))
		{
			return std::nullopt;
		}

		const bool still_on = (CooldownReason::SpaModeOff == m_HeaterCooldown->reason) ? SpaMode() : (true == AnyFilterPumpRunning());
		return still_on ? std::make_optional(m_HeaterCooldown->reason) : std::nullopt;
	}

	bool DataHub::IsCoolingAfterHeating(std::chrono::steady_clock::time_point now) const
	{
		return !IsHeaterCooldownDisabled
			&& !m_IsHeating
			&& m_LastHeating.has_value()
			&& ((now - m_LastHeating.value()) <= COOLDOWN_AFTER_HEATING)
			&& (true == AnyFilterPumpRunning());
	}

	PanelActivities DataHub::PanelActivity(std::chrono::steady_clock::time_point now) const
	{
		m_ThreadChecker.Check();
		if (HasSeparateEquipment())
		{
			// The other known times and causes are from panels with one filter pump.
			return HeaterCooldown(now).has_value() ? PanelActivities::HeaterCooldown : PanelActivities::NoActivity;
		}
		if (HeaterCooldown(now).has_value() && m_HeaterCooldown->is_for_solar)
		{
			return PanelActivities::SolarHeatHold;
		}
		if (HeaterCooldown(now).has_value() || IsCoolingAfterHeating(now))
		{
			return PanelActivities::HeaterCooldown;
		}
		if (m_TemperatureCheck.IsInProgress(now))
		{
			return PanelActivities::TemperatureCheck;
		}
		return PanelActivities::NoActivity;
	}

	void DataHub::UpdatePanelActivity(std::chrono::steady_clock::time_point now)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("DataHub::UpdatePanelActivity", std::source_location::current());

		m_ThreadChecker.Check();
		if (IsAnyHeaterOn())
		{
			m_HeaterLastOn = now;
		}
		if (IsWaterHeaterOn())
		{
			m_WaterHeaterLastOn = now;
		}
		if (!HasSeparateEquipment())
		{
			FollowSharedPump(now);
		}

		const auto activity = PanelActivity(now);
		if (activity == m_PublishedActivity)
		{
			if (HeaterCooldown(now).has_value() != m_PublishedHeaterCooldown)
			{
				PublishCirculationState(now);
			}
			return;
		}

		switch (activity)
		{
		case PanelActivities::HeaterCooldown:
			LogInfo(Channel::Equipment, "The panel keeps the water moving so that the heater cools down");
			break;
		case PanelActivities::SolarHeatHold:
			LogInfo(Channel::Equipment, "The panel keeps the water moving although it was switched off: solar heat was on");
			break;
		case PanelActivities::TemperatureCheck:
			LogInfo(Channel::Equipment, "The panel started the filter pump: the time agrees with its regular check of the water temperature");
			break;
		case PanelActivities::NoActivity:
			LogInfo(Channel::Equipment, std::format("Panel activity ended: {}", magic_enum::enum_name(m_PublishedActivity)));
			break;
		}
		PublishCirculationState(now);
	}

	void DataHub::FollowSharedPump(std::chrono::steady_clock::time_point now)
	{
		m_IsHeating = std::ranges::any_of(Heaters(), [](const auto& heater)
			{
				using namespace AuxillaryTraitsTypes;
				const bool is_solar = (BodyOfWaterIds::Shared == heater->AuxillaryTraits.TryGet(BodyOfWaterTrait{}));
				return !is_solar && (HeaterStatuses::Heating == heater->AuxillaryTraits.TryGet(HeaterStatusTrait{}));
			});
		if (m_IsHeating)
		{
			m_LastHeating = now;
		}
		else if (true != AnyFilterPumpRunning())
		{
			// The pump stopped, so the cooldown is over, also if the pump starts again.
			m_LastHeating.reset();
		}

		if (!HeaterCooldown(now).has_value())
		{
			// Do not let an old cooldown come back when the pump starts again.
			m_HeaterCooldown.reset();
		}
		m_TemperatureCheck.Update(TemperatureCheckState(), now);
	}

	void DataHub::NoteFilterPumpCommandedOn(std::chrono::steady_clock::time_point now)
	{
		m_ThreadChecker.Check();
		m_HeaterCooldown.reset();
		m_TemperatureCheck.NotePumpCommand(now);
		m_FilterPumpCommandedOnAt = now;
	}

	void DataHub::NoteFilterPumpCommandedOff(std::chrono::steady_clock::time_point now)
	{
		m_ThreadChecker.Check();
		m_FilterPumpCommandedOffAt = now;
	}

	std::optional<std::chrono::steady_clock::time_point> DataHub::FilterPumpCommandedOnAt() const
	{
		return m_FilterPumpCommandedOnAt;
	}

	std::optional<std::chrono::steady_clock::time_point> DataHub::FilterPumpCommandedOffAt() const
	{
		return m_FilterPumpCommandedOffAt;
	}

	TemperatureCheckDetector::PanelState DataHub::TemperatureCheckState() const
	{
		TemperatureCheckDetector::PanelState state;
		state.IsSpaMode = SpaMode();
		state.IsNormalMode = (Kernel::EquipmentMode::Normal == m_Mode);

		// A pump with an unknown state says nothing, unless another pump runs.
		const auto pumps = FilterPumps();
		const auto is_reported = [](const auto& pump, bool is_on) { return is_on == AuxillaryTraitsTypes::ReportedOnState(*pump); };
		if (std::ranges::any_of(pumps, [&](const auto& pump) { return is_reported(pump, true); }))
		{
			state.IsPumpOn = true;
		}
		else if (!pumps.empty() && std::ranges::all_of(pumps, [&](const auto& pump) { return is_reported(pump, false); }))
		{
			state.IsPumpOn = false;
		}

		for (const auto& heater : Heaters())
		{
			if (const auto is_on = AuxillaryTraitsTypes::ReportedOnState(*heater); is_on.has_value())
			{
				state.EnabledHeaters.emplace(heater->Id(), is_on.value());
			}
		}

		if (PanelClock.has_value())
		{
			const auto age = std::chrono::floor<std::chrono::minutes>(std::chrono::system_clock::now() - PanelClock->ReadAt);
			const auto panel_time = PanelClock->PanelTime + age;
			state.TimeOfDay = panel_time - std::chrono::floor<std::chrono::days>(panel_time);
		}

		return state;
	}

	Kernel::EquipmentMode DataHub::Mode() const
	{
		return m_Mode;
	}

	void DataHub::Mode(Kernel::EquipmentMode mode)
	{
		m_ThreadChecker.Check();
		if (mode == m_Mode)
		{
			return;
		}

		m_Mode = mode;
		SystemStateSignal();
	}

	std::optional<bool> DataHub::FreezeProtectionActive() const
	{
		return m_FreezeProtectionActive;
	}

	void DataHub::FreezeProtectionActive(bool is_active)
	{
		m_ThreadChecker.Check();
		if (is_active == m_FreezeProtectionActive)
		{
			return;
		}

		m_FreezeProtectionActive = is_active;
		SystemStateSignal();
	}

	const std::vector<Kernel::OneTouchButton>& DataHub::OneTouchButtons() const
	{
		return m_OneTouchButtons;
	}

	void DataHub::OneTouchButtons(std::vector<Kernel::OneTouchButton> buttons)
	{
		m_ThreadChecker.Check();
		if (buttons == m_OneTouchButtons)
		{
			return;
		}

		m_OneTouchButtons = std::move(buttons);
		SystemStateSignal();
	}

	void DataHub::ApplyPoolConfiguration(PoolConfigurations config, ConfigurationSource source, BodyOfWaterIds single_body_kind)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("DataHub::ApplyPoolConfiguration", std::source_location::current());

		m_ThreadChecker.Check();
		const bool is_changed = (PoolConfiguration != config);
		PoolConfiguration = config;
		PoolConfigurationSource = source;

		if (m_Bodies.empty())
		{
			AddBodiesOfConfiguration(config, single_body_kind);
		}

		if (is_changed && HasSeparateEquipment())
		{
			AdoptUntypedFilterPumps();
			if (HasAnyFilterPumps())
			{
				UpdateActiveBodiesFromPumps();
			}
		}

		if (is_changed)
		{
			SystemStateSignal();
		}
	}

	void DataHub::AddBodiesOfConfiguration(PoolConfigurations config, BodyOfWaterIds single_body_kind)
	{
		using enum PoolConfigurations;
		switch (config)
		{
		case DualBody_SharedEquipment:
		case DualBody_DualEquipment:
			AddBody(BodyOfWater{ BodyOfWaterIds::Pool, "Pool" });
			AddBody(BodyOfWater{ BodyOfWaterIds::Spa, "Spa" });
			break;
		case SingleBody:
			// Pool-only (default) or spa-only - the single body is whichever the user configured.
			if (single_body_kind == BodyOfWaterIds::Spa)
			{
				AddBody(BodyOfWater{ BodyOfWaterIds::Spa, "Spa" });
			}
			else
			{
				AddBody(BodyOfWater{ BodyOfWaterIds::Pool, "Pool" });
			}
			break;
		default:
			break;
		}

		// The Jandy controller always has exactly one active body. For a single-body system that
		// is necessarily its only body (pool-only -> pool, spa-only -> spa); for a dual-body system
		// the active body follows the current circulation mode (Pool by default).
		if (config == PoolConfigurations::SingleBody)
		{
			if (!m_Bodies.empty())
			{
				m_Bodies.front().IsActive(true);
			}
		}
		else
		{
			bool spa_active = (CirculationMode == CirculationModes::Spa
				|| CirculationMode == CirculationModes::SpaFill
				|| CirculationMode == CirculationModes::SpaDrain);

			if (auto pool = GetBody(BodyOfWaterIds::Pool))
			{
				pool->get().IsActive(!spa_active);
			}

			if (auto spa = GetBody(BodyOfWaterIds::Spa))
			{
				spa->get().IsActive(spa_active);
			}
		}
	}

	void DataHub::AddBody(BodyOfWater body)
	{
		m_ThreadChecker.Check();
		// Avoid duplicates
		for (const auto& existing : m_Bodies)
		{
			if (existing.Id() == body.Id())
			{
				return;
			}
		}

		m_Bodies.push_back(std::move(body));
	}

	std::optional<std::reference_wrapper<BodyOfWater>> DataHub::GetBody(BodyOfWaterIds id)
	{
		m_ThreadChecker.Check();
		for (auto& body : m_Bodies)
		{
			if (body.Id() == id)
			{
				return body;
			}
		}

		return std::nullopt;
	}

	std::optional<std::reference_wrapper<const BodyOfWater>> DataHub::GetBody(BodyOfWaterIds id) const
	{
		m_ThreadChecker.Check();
		for (const auto& body : m_Bodies)
		{
			if (body.Id() == id)
			{
				return body;
			}
		}

		return std::nullopt;
	}

	std::optional<std::reference_wrapper<BodyOfWater>> DataHub::ActiveBody()
	{
		m_ThreadChecker.Check();
		for (auto& body : m_Bodies)
		{
			if (body.IsActive())
			{
				return body;
			}
		}

		return std::nullopt;
	}

	const std::vector<BodyOfWater>& DataHub::Bodies() const
	{
		m_ThreadChecker.Check();
		return m_Bodies;
	}

	std::optional<Kernel::Temperature> DataHub::AirTemp() const
	{
		m_ThreadChecker.Check();
		return m_AirTemp;
	}

	std::optional<Kernel::Temperature> DataHub::PoolTemp() const
	{
		m_ThreadChecker.Check();
		if (auto body = GetBody(BodyOfWaterIds::Pool))
		{
			return body->get().CurrentTemp();
		}

		return m_PoolTemp;
	}

	std::optional<Kernel::Temperature> DataHub::SpaTemp() const
	{
		m_ThreadChecker.Check();
		if (auto body = GetBody(BodyOfWaterIds::Spa))
		{
			return body->get().CurrentTemp();
		}

		return m_SpaTemp;
	}

	std::optional<Kernel::Temperature> DataHub::FreezeProtectPoint() const
	{
		m_ThreadChecker.Check();
		return m_FreezeProtectPoint;
	}

	void DataHub::AirTemp(const Kernel::Temperature& air_temp)
	{
		m_ThreadChecker.Check();
		// The controller re-reports temperatures every poll; only fan out the event on an actual
		// value change. The timestamp is still re-stamped each call so staleness/liveness tracking
		// (and the periodic MQTT/WebSocket heartbeat) continue to work.
		const bool changed = TemperatureChanged(m_AirTemp, air_temp);

		m_AirTemp = air_temp;
		m_AirTempUpdatedAt = std::chrono::system_clock::now();
		Factory::ProfilerFactory::Instance().Get()->PlotValue("Air Temp", air_temp.InCelsius().value());

		if (!changed)
		{
			return;
		}

		EmitTemperatureEvent([&air_temp](DataHub_ConfigEvent_Temperature& update_event)
			{
				update_event.AirTemp(air_temp);
			});
	}

	void DataHub::PoolTemp(const Kernel::Temperature& pool_temp)
	{
		m_ThreadChecker.Check();
		const bool changed = TemperatureChanged(m_PoolTemp, pool_temp);

		m_PoolTemp = pool_temp;
		m_PoolTempUpdatedAt = std::chrono::system_clock::now();

		if (auto body = GetBody(BodyOfWaterIds::Pool))
		{
			body->get().CurrentTemp(pool_temp);
		}

		Factory::ProfilerFactory::Instance().Get()->PlotValue("Pool Temp", pool_temp.InCelsius().value());

		if (!changed)
		{
			return;
		}

		EmitTemperatureEvent([&pool_temp](DataHub_ConfigEvent_Temperature& update_event)
			{
				update_event.PoolTemp(pool_temp);
			});
	}

	void DataHub::SpaTemp(const Kernel::Temperature& spa_temp)
	{
		m_ThreadChecker.Check();
		const bool changed = TemperatureChanged(m_SpaTemp, spa_temp);

		m_SpaTemp = spa_temp;
		m_SpaTempUpdatedAt = std::chrono::system_clock::now();

		if (auto body = GetBody(BodyOfWaterIds::Spa))
		{
			body->get().CurrentTemp(spa_temp);
		}

		Factory::ProfilerFactory::Instance().Get()->PlotValue("Spa Temp", spa_temp.InCelsius().value());

		if (!changed)
		{
			return;
		}

		EmitTemperatureEvent([&spa_temp](DataHub_ConfigEvent_Temperature& update_event)
			{
				update_event.SpaTemp(spa_temp);
			});
	}

	std::optional<Kernel::Temperature> DataHub::PoolTempSetpoint() const
	{
		m_ThreadChecker.Check();
		if (auto body = GetBody(BodyOfWaterIds::Pool))
		{
			return body->get().TempSetpoint();
		}

		return m_PoolTempSetpoint;
	}

	bool DataHub::HasSecondPoolSetpoint() const
	{
		return (PoolConfigurations::SingleBody == PoolConfiguration) || (PoolConfigurations::Unknown == PoolConfiguration);
	}

	std::optional<Kernel::Temperature> DataHub::PoolTempSetpoint2() const
	{
		m_ThreadChecker.Check();
		// TEMP2 is a second setpoint for the SAME pool body (not a separate body of water), so it
		// is held directly rather than via GetBody(Pool) (which already holds TEMP1).
		return HasSecondPoolSetpoint() ? m_PoolTempSetpoint2 : std::nullopt;
	}

	std::optional<bool> DataHub::PoolHeater2Enabled() const
	{
		m_ThreadChecker.Check();
		return HasSecondPoolSetpoint() ? m_PoolHeater2Enabled : std::nullopt;
	}

	std::optional<Kernel::Temperature> DataHub::SpaTempSetpoint() const
	{
		m_ThreadChecker.Check();
		if (auto body = GetBody(BodyOfWaterIds::Spa))
		{
			return body->get().TempSetpoint();
		}

		return m_SpaTempSetpoint;
	}

	void DataHub::PoolTempSetpoint(const Kernel::Temperature& pool_temp_setpoint)
	{
		m_ThreadChecker.Check();
		const bool changed = TemperatureChanged(m_PoolTempSetpoint, pool_temp_setpoint);

		m_PoolTempSetpoint = pool_temp_setpoint;
		m_PoolTempSetpointUpdatedAt = std::chrono::system_clock::now();

		if (auto body = GetBody(BodyOfWaterIds::Pool))
		{
			body->get().TempSetpoint(pool_temp_setpoint);
		}

		Factory::ProfilerFactory::Instance().Get()->PlotValue("Pool Temp Setpoint", pool_temp_setpoint.InCelsius().value());

		if (!changed)
		{
			return;
		}

		EmitTemperatureEvent([&pool_temp_setpoint](DataHub_ConfigEvent_Temperature& update_event)
			{
				update_event.PoolSetpoint(pool_temp_setpoint);
			});
	}

	void DataHub::PoolTempSetpoint2(const Kernel::Temperature& pool_temp_setpoint_2)
	{
		m_ThreadChecker.Check();
		const bool changed = TemperatureChanged(m_PoolTempSetpoint2, pool_temp_setpoint_2);

		m_PoolTempSetpoint2 = pool_temp_setpoint_2;
		m_PoolTempSetpoint2UpdatedAt = std::chrono::system_clock::now();

		Factory::ProfilerFactory::Instance().Get()->PlotValue("Pool Temp Setpoint 2", pool_temp_setpoint_2.InCelsius().value());

		if (!changed || !HasSecondPoolSetpoint())
		{
			return;
		}

		EmitTemperatureEvent([&pool_temp_setpoint_2](DataHub_ConfigEvent_Temperature& update_event)
			{
				update_event.PoolSetpoint2(pool_temp_setpoint_2);
			});
	}

	void DataHub::PoolHeater2Enabled(bool pool_heater_2_enabled)
	{
		m_ThreadChecker.Check();
		const bool changed = (m_PoolHeater2Enabled != pool_heater_2_enabled);

		m_PoolHeater2Enabled = pool_heater_2_enabled;

		if (!changed || !HasSecondPoolSetpoint())
		{
			return;
		}

		EmitTemperatureEvent([pool_heater_2_enabled](DataHub_ConfigEvent_Temperature& update_event)
			{
				update_event.PoolHeater2Enabled(pool_heater_2_enabled);
			});
	}

	void DataHub::SpaTempSetpoint(const Kernel::Temperature& spa_temp_setpoint)
	{
		m_ThreadChecker.Check();
		const bool changed = TemperatureChanged(m_SpaTempSetpoint, spa_temp_setpoint);

		m_SpaTempSetpoint = spa_temp_setpoint;
		m_SpaTempSetpointUpdatedAt = std::chrono::system_clock::now();

		if (auto body = GetBody(BodyOfWaterIds::Spa))
		{
			body->get().TempSetpoint(spa_temp_setpoint);
		}

		Factory::ProfilerFactory::Instance().Get()->PlotValue("Spa Temp Setpoint", spa_temp_setpoint.InCelsius().value());

		if (!changed)
		{
			return;
		}

		EmitTemperatureEvent([&spa_temp_setpoint](DataHub_ConfigEvent_Temperature& update_event)
			{
				update_event.SpaSetpoint(spa_temp_setpoint);
			});
	}

	Kernel::TemperatureUnits DataHub::SystemTemperatureUnits() const
	{
		m_ThreadChecker.Check();
		return m_SystemTemperatureUnits;
	}

	bool DataHub::IsSystemTemperatureUnitKnown() const
	{
		m_ThreadChecker.Check();
		return m_IsSystemTemperatureUnitKnown;
	}

	void DataHub::SystemTemperatureUnits(Kernel::TemperatureUnits units)
	{
		m_ThreadChecker.Check();
		m_SystemTemperatureUnits = units;
		m_IsSystemTemperatureUnitKnown = true;

		// Deliberately does NOT emit a ConfigUpdateSignal: DataHub_ConfigEvent_Temperature
		// carries no temperature-units field, so an emitted event would be an empty
		// ({}) no-op for WebSocket/MQTT consumers. If a units change ever needs to be
		// surfaced, add a units field to the temperature event (owned by the hub-events
		// unit) and emit it here via EmitTemperatureEvent.
	}

	void DataHub::FreezeProtectPoint(const Kernel::Temperature& freeze_protect_point)
	{
		m_ThreadChecker.Check();
		m_FreezeProtectPoint = freeze_protect_point;
		m_FreezeProtectPointUpdatedAt = std::chrono::system_clock::now();

		// Deliberately does NOT emit a ConfigUpdateSignal: DataHub_ConfigEvent_Temperature
		// carries no freeze-protect field, so an emitted event would be an empty ({})
		// no-op for WebSocket/MQTT consumers. If the freeze-protect setpoint ever needs
		// to be surfaced, add a field to the temperature event (owned by the hub-events
		// unit) and emit it here via EmitTemperatureEvent.
	}

	std::optional<std::chrono::system_clock::time_point> DataHub::AirTempUpdatedAt() const
	{
		m_ThreadChecker.Check();
		return m_AirTempUpdatedAt;
	}

	std::optional<std::chrono::system_clock::time_point> DataHub::PoolTempUpdatedAt() const
	{
		m_ThreadChecker.Check();
		return m_PoolTempUpdatedAt;
	}

	std::optional<std::chrono::system_clock::time_point> DataHub::SpaTempUpdatedAt() const
	{
		m_ThreadChecker.Check();
		return m_SpaTempUpdatedAt;
	}

	std::optional<std::chrono::system_clock::time_point> DataHub::PoolTempSetpointUpdatedAt() const
	{
		m_ThreadChecker.Check();
		return m_PoolTempSetpointUpdatedAt;
	}

	std::optional<std::chrono::system_clock::time_point> DataHub::SpaTempSetpointUpdatedAt() const
	{
		m_ThreadChecker.Check();
		return m_SpaTempSetpointUpdatedAt;
	}

	std::optional<std::chrono::system_clock::time_point> DataHub::FreezeProtectPointUpdatedAt() const
	{
		m_ThreadChecker.Check();
		return m_FreezeProtectPointUpdatedAt;
	}

	std::optional<std::chrono::system_clock::time_point> DataHub::PoolTempSetpoint2UpdatedAt() const
	{
		m_ThreadChecker.Check();
		return m_PoolTempSetpoint2UpdatedAt;
	}

	bool DataHub::IsStale(const std::optional<std::chrono::system_clock::time_point>& updated_at) const
	{
		m_ThreadChecker.Check();
		// A never-set temperature is null, not stale.
		if (!updated_at.has_value())
		{
			return false;
		}

		return (std::chrono::system_clock::now() - updated_at.value()) > TemperatureStalenessThreshold;
	}

	bool DataHub::AirTempIsStale() const
	{
		m_ThreadChecker.Check();
		return IsStale(m_AirTempUpdatedAt);
	}

	bool DataHub::PoolTempIsStale() const
	{
		m_ThreadChecker.Check();
		return IsStale(m_PoolTempUpdatedAt);
	}

	bool DataHub::SpaTempIsStale() const
	{
		m_ThreadChecker.Check();
		return IsStale(m_SpaTempUpdatedAt);
	}

	std::optional<Kernel::Temperature> DataHub::CurrentTempForReporting(BodyOfWaterIds body_id) const
	{
		m_ThreadChecker.Check();
		// An inactive body on a dual-body system keeps broadcasting a junk current temperature
		// (~1C) - surface it as unavailable rather than a misleading value.
		if (auto body = GetBody(body_id); body && !body->get().IsActive())
		{
			return std::nullopt;
		}

		switch (body_id)
		{
		case BodyOfWaterIds::Pool: return PoolTemp();
		case BodyOfWaterIds::Spa:  return SpaTemp();
		default:                   return std::nullopt;
		}
	}

	Kernel::ORP DataHub::ORP() const
	{
		m_ThreadChecker.Check();
		return m_ORP;
	}

	Kernel::pH DataHub::pH() const
	{
		m_ThreadChecker.Check();
		return m_pH;
	}

	ppm_quantity DataHub::SaltLevel() const
	{
		m_ThreadChecker.Check();
		return m_SaltLevel;
	}

	void DataHub::ORP(const Kernel::ORP& orp)
	{
		m_ThreadChecker.Check();
		// Chemistry is re-reported every poll; only fan out the event on an actual value change.
		const bool changed = !(m_ORP == orp);

		m_ORP = orp;

		if (!changed)
		{
			return;
		}

		EmitChemistryEvent([this](DataHub_ConfigEvent_Chemistry& update_event)
			{
				update_event.ORP(m_ORP);
			});
	}

	void DataHub::pH(const Kernel::pH& pH)
	{
		m_ThreadChecker.Check();
		const bool changed = !(m_pH == pH);

		m_pH = pH;

		if (!changed)
		{
			return;
		}

		EmitChemistryEvent([this](DataHub_ConfigEvent_Chemistry& update_event)
			{
				update_event.pH(m_pH);
			});
	}

	void DataHub::SaltLevel(const ppm_quantity& salt_level_in_ppm)
	{
		m_ThreadChecker.Check();
		const bool changed = (m_SaltLevel != salt_level_in_ppm);

		m_SaltLevel = salt_level_in_ppm;

		if (!changed)
		{
			return;
		}

		EmitChemistryEvent([this](DataHub_ConfigEvent_Chemistry& update_event)
			{
				update_event.SaltLevel(m_SaltLevel);
			});
	}

	const std::optional<ChemistryControllerSettings>& DataHub::ChemistryController() const
	{
		m_ThreadChecker.Check();
		return m_ChemistryController;
	}

	const std::optional<ChemistryControllerSettings>& DataHub::LastKnownChemistryController() const
	{
		m_ThreadChecker.Check();
		return m_LastKnownChemistryController;
	}

	void DataHub::RestoreChemistryController(const ChemistryControllerSettings& settings)
	{
		m_ThreadChecker.Check();
		m_LastKnownChemistryController = settings.AsCached();
	}

	bool DataHub::HasPowerCenter(Kernel::PowerCenterIds power_center) const
	{
		const auto index = static_cast<std::size_t>(std::to_underlying(power_center));
		return (index < ExpectedPowerCenterCount) || ((1 < ExpectedPowerCenterCount) && AnsweringPowerCenters[index]);
	}

	uint8_t DataHub::PowerCenterCount() const
	{
		uint8_t count{ ExpectedPowerCenterCount };
		for (uint8_t index = ExpectedPowerCenterCount; index < Kernel::MAX_POWER_CENTERS; ++index)
		{
			if (HasPowerCenter(static_cast<Kernel::PowerCenterIds>(index)))
			{
				count = static_cast<uint8_t>(index + 1);
			}
		}
		return count;
	}

	uint8_t DataHub::AuxillaryCount() const
	{
		uint8_t count{ ExpectedAuxillaryCount };
		for (uint8_t index = ExpectedPowerCenterCount; index < Kernel::MAX_POWER_CENTERS; ++index)
		{
			if (HasPowerCenter(static_cast<Kernel::PowerCenterIds>(index)))
			{
				count = static_cast<uint8_t>(count + Kernel::POWER_CENTER_AUX_CAPACITY[index]);
			}
		}
		return count;
	}

	void DataHub::ChemistryController(const std::optional<ChemistryControllerSettings>& settings)
	{
		m_ThreadChecker.Check();

		if (m_ChemistryController == settings)
		{
			return;
		}

		m_ChemistryController = settings;
		if (settings.has_value())
		{
			m_LastKnownChemistryController = settings;
		}

		EmitChemistryEvent([this](DataHub_ConfigEvent_Chemistry& update_event)
			{
				update_event.Controller(m_ChemistryController);
			});
	}

	std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> DataHub::DevicesOfType(AuxillaryTraitsTypes::AuxillaryTypes type) const
	{
		m_ThreadChecker.Check();
		return Devices.FindByTrait(AuxillaryTraitsTypes::AuxillaryTypeTrait{}, type);
	}

	std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> DataHub::Auxillaries() const
	{
		m_ThreadChecker.Check();
		return DevicesOfType(AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
	}

	std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> DataHub::Chlorinators() const
	{
		m_ThreadChecker.Check();
		return DevicesOfType(AuxillaryTraitsTypes::AuxillaryTypes::Chlorinator);
	}

	std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> DataHub::Heaters() const
	{
		m_ThreadChecker.Check();
		return DevicesOfType(AuxillaryTraitsTypes::AuxillaryTypes::Heater);
	}

	std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> DataHub::Lights() const
	{
		m_ThreadChecker.Check();
		return DevicesOfType(AuxillaryTraitsTypes::AuxillaryTypes::Light);
	}

	std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> DataHub::Pumps() const
	{
		m_ThreadChecker.Check();
		return DevicesOfType(AuxillaryTraitsTypes::AuxillaryTypes::Pump);
	}

	std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> DataHub::FilterPumps() const
	{
		m_ThreadChecker.Check();
		return Devices.FindByTrait(AuxillaryTraitsTypes::PumpTypeTrait{}, PumpTypes::FilterCirculation);
	}

	uint32_t DataHub::CountOfType(AuxillaryTraitsTypes::AuxillaryTypes type) const
	{
		m_ThreadChecker.Check();
		return Devices.CountByTrait(AuxillaryTraitsTypes::AuxillaryTypeTrait{}, type);
	}

	bool DataHub::HasAnyOfType(AuxillaryTraitsTypes::AuxillaryTypes type) const
	{
		m_ThreadChecker.Check();
		return Devices.HasAnyByTrait(AuxillaryTraitsTypes::AuxillaryTypeTrait{}, type);
	}

	uint32_t DataHub::CountFilterPumps() const
	{
		m_ThreadChecker.Check();
		return Devices.CountByTrait(AuxillaryTraitsTypes::PumpTypeTrait{}, PumpTypes::FilterCirculation);
	}

	bool DataHub::HasAnyFilterPumps() const
	{
		m_ThreadChecker.Check();
		return Devices.HasAnyByTrait(AuxillaryTraitsTypes::PumpTypeTrait{}, PumpTypes::FilterCirculation);
	}

	std::optional<std::shared_ptr<Kernel::AuxillaryDevice>> DataHub::FilterPump()
	{
		m_ThreadChecker.Check();
		auto pumps = FilterPumps();
		if (pumps.empty())
		{
			return std::nullopt;
		}
		return pumps.front();
	}

	std::size_t DataHub::AdoptUntypedFilterPumps()
	{
		m_ThreadChecker.Check();
		using namespace AuxillaryTraitsTypes;

		const auto equals_ignoring_case = [](const std::string& lhs, const std::string& rhs)
		{
			return std::ranges::equal(lhs, rhs, [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
		};

		std::size_t adopted{ 0 };

		for (const auto& pump : Pumps())
		{
			const auto label = pump->AuxillaryTraits.TryGet(LabelTrait{});
			if (pump->AuxillaryTraits.Has(PumpTypeTrait{}) || !label.has_value())
			{
				continue;
			}

			const bool is_pool_pump = HasSeparateEquipment() && equals_ignoring_case(label.value(), LabelTrait::COMMON_LABEL_POOL_PUMP);
			const bool is_spa_pump = HasSeparateEquipment() && equals_ignoring_case(label.value(), LabelTrait::COMMON_LABEL_SPA_PUMP);
			if (!is_pool_pump && !is_spa_pump && !equals_ignoring_case(label.value(), LabelTrait::COMMON_LABEL_FILTER_PUMP))
			{
				continue;
			}

			pump->AuxillaryTraits.Set(PumpTypeTrait{}, PumpTypes::FilterCirculation);
			if (is_pool_pump || is_spa_pump)
			{
				pump->AuxillaryTraits.Set(BodyOfWaterTrait{}, is_spa_pump ? BodyOfWaterIds::Spa : BodyOfWaterIds::Pool);
			}
			++adopted;

			LogInfo(Channel::Equipment, std::format("DataHub: adopted an untyped '{}' device as a filter circulation pump", label.value()));
		}

		// Before the app knew the type of the panel, it could make an entry for one shared pump.
		if (HasSeparateEquipment())
		{
			const auto pumps = FilterPumps();
			const auto has_label = [&equals_ignoring_case](const auto& pump, const std::string& name)
			{
				const auto label = pump->AuxillaryTraits.TryGet(LabelTrait{});
				return label.has_value() && equals_ignoring_case(label.value(), name);
			};
			if (std::ranges::any_of(pumps, [&](const auto& pump) { return has_label(pump, LabelTrait::COMMON_LABEL_POOL_PUMP); }))
			{
				for (const auto& pump : pumps)
				{
					if (has_label(pump, LabelTrait::COMMON_LABEL_FILTER_PUMP))
					{
						LogInfo(Channel::Equipment, "DataHub: removed the 'Filter Pump' entry; this panel has a pool pump and a spa pump");
						Devices.Remove(pump);
					}
				}
			}
		}

		return adopted;
	}

	std::shared_ptr<Kernel::AuxillaryDevice> DataHub::BodyPump(BodyOfWaterIds body) const
	{
		m_ThreadChecker.Check();
		if (!HasSeparateEquipment())
		{
			return nullptr;
		}

		const auto pumps = FilterPumps();
		const auto pump = std::ranges::find_if(pumps, [body](const auto& candidate)
			{
				return body == candidate->AuxillaryTraits.TryGet(AuxillaryTraitsTypes::BodyOfWaterTrait{});
			});
		return (pumps.end() != pump) ? *pump : nullptr;
	}

	std::optional<bool> DataHub::IsBodyPumpRunning(BodyOfWaterIds body) const
	{
		const auto pump = BodyPump(body);
		return (nullptr != pump) ? AuxillaryTraitsTypes::ReportedOnState(*pump) : std::nullopt;
	}

	std::optional<bool> DataHub::AnyFilterPumpRunning() const
	{
		m_ThreadChecker.Check();
		const auto pumps = FilterPumps();
		if (pumps.empty())
		{
			// No filter pump discovered: report "unknown" rather than "not running", so a caller
			// never explains an idle chlorinator with a pump it has never seen.
			return std::nullopt;
		}

		for (const auto& pump : pumps)
		{
			if (auto status = pump->AuxillaryTraits.TryGet(AuxillaryTraitsTypes::PumpStatusTrait{});
				status.has_value() && (PumpStatuses::Running == status.value()))
			{
				return true;
			}
		}

		return false;
	}

	std::optional<uint8_t> DataHub::ChlorinatorResolvedSetpoint(const AuxillaryDevice& chlorinator) const
	{
		m_ThreadChecker.Check();
		using namespace AuxillaryTraitsTypes;

		// Configured value first; the passive last-generating % is only a display fallback for a
		// chlorinator that has never had its setpoint scraped.
		if (const auto configured = ChlorinatorConfiguredSetpoint(chlorinator); configured.has_value())
		{
			return configured;
		}

		if (auto value = chlorinator.AuxillaryTraits.TryGet(ChlorinatorLastGeneratingTrait{}); value.has_value())
		{
			return static_cast<uint8_t>(value.value());
		}

		return std::nullopt;
	}

	std::optional<uint8_t> DataHub::ChlorinatorConfiguredSetpoint(const AuxillaryDevice& chlorinator) const
	{
		m_ThreadChecker.Check();
		using namespace AuxillaryTraitsTypes;

		const auto trait_value = [&chlorinator](auto trait) -> std::optional<uint8_t>
		{
			if (auto value = chlorinator.AuxillaryTraits.TryGet(trait); value.has_value())
			{
				return static_cast<uint8_t>(value.value());
			}
			return std::nullopt;
		};

		const auto pool_setpoint = trait_value(ChlorinatorPoolSetpointTrait{});
		const auto spa_setpoint = trait_value(ChlorinatorSpaSetpointTrait{});

		// With separate equipment both bodies can be active. The app then shows the pool target.
		const auto is_active = [this](BodyOfWaterIds id)
		{
			const auto body = GetBody(id);
			return body.has_value() && body->get().IsActive();
		};
		const bool spa_active = is_active(BodyOfWaterIds::Spa) && !is_active(BodyOfWaterIds::Pool);

		if (spa_active && spa_setpoint.has_value()) { return spa_setpoint; }
		if (!spa_active && pool_setpoint.has_value()) { return pool_setpoint; }
		if (pool_setpoint.has_value()) { return pool_setpoint; }   // active body unknown -> prefer pool
		if (spa_setpoint.has_value()) { return spa_setpoint; }

		return std::nullopt;
	}

	void DataHub::RequestChlorinatorSetpointRefresh()
	{
		m_ThreadChecker.Check();
		m_ChlorinatorSetpointRefreshRequested = true;
	}

	bool DataHub::ConsumeChlorinatorSetpointRefreshRequest(std::chrono::steady_clock::time_point now)
	{
		m_ThreadChecker.Check();

		// The panel did not come to the target of a command in time, so read its value again.
		std::erase_if(m_ExpectedChlorinatorSetpoints, [this, now](const auto& entry)
			{
				const bool is_over = (now >= entry.second.until);
				m_ChlorinatorSetpointRefreshRequested = m_ChlorinatorSetpointRefreshRequested || (is_over && entry.second.is_old_value_reported);
				return is_over;
			});

		return std::exchange(m_ChlorinatorSetpointRefreshRequested, false);
	}

	void DataHub::NoteChlorinatorSetpointCommand()
	{
		m_ThreadChecker.Check();
		m_LastChlorinatorSetpointCommand = std::chrono::steady_clock::now();
	}

	bool DataHub::ChlorinatorSetpointCommandWithin(std::chrono::seconds window) const
	{
		m_ThreadChecker.Check();
		return m_LastChlorinatorSetpointCommand.has_value()
			&& ((std::chrono::steady_clock::now() - m_LastChlorinatorSetpointCommand.value()) < window);
	}

	void DataHub::MarkChlorinatorSetpointCached(BodyOfWaterIds body)
	{
		m_ThreadChecker.Check();
		if (BodyOfWaterIds::Pool == body)
		{
			m_ChlorinatorPoolSetpointCached = true;
		}
		else if (BodyOfWaterIds::Spa == body)
		{
			m_ChlorinatorSpaSetpointCached = true;
		}
	}

	void DataHub::ConfirmChlorinatorSetpoint(BodyOfWaterIds body)
	{
		m_ThreadChecker.Check();
		if (BodyOfWaterIds::Pool == body)
		{
			m_ChlorinatorPoolSetpointCached = false;
		}
		else if (BodyOfWaterIds::Spa == body)
		{
			m_ChlorinatorSpaSetpointCached = false;
		}
	}

	bool DataHub::ChlorinatorSetpointsCached() const
	{
		m_ThreadChecker.Check();
		return m_ChlorinatorPoolSetpointCached || m_ChlorinatorSpaSetpointCached;
	}

	void DataHub::NoteChlorinatorSetpointReported(BodyOfWaterIds body, uint8_t percentage)
	{
		m_ReportedChlorinatorSetpoints[body] = ReportedChlorinatorSetpoint{ percentage, std::chrono::system_clock::now() };
	}

	bool DataHub::ChlorinatorSetpointReportedSince(BodyOfWaterIds body, uint8_t percentage, std::chrono::system_clock::time_point since) const
	{
		const auto it = m_ReportedChlorinatorSetpoints.find(body);
		return (m_ReportedChlorinatorSetpoints.end() != it) && (it->second.percentage == percentage) && (it->second.at >= since);
	}

	void DataHub::ExpectChlorinatorSetpoint(BodyOfWaterIds body, uint8_t percentage, SetpointClock::time_point now)
	{
		m_ThreadChecker.Check();
		m_ExpectedChlorinatorSetpoints[body] = ExpectedChlorinatorSetpoint{ .percentage = percentage, .until = now + CHLORINATOR_COMMAND_SETTLE_TIME };
	}

	void DataHub::ForgetExpectedChlorinatorSetpoint(BodyOfWaterIds body, uint8_t percentage)
	{
		m_ThreadChecker.Check();
		if (const auto it = m_ExpectedChlorinatorSetpoints.find(body); (m_ExpectedChlorinatorSetpoints.end() != it) && (it->second.percentage == percentage))
		{
			m_ExpectedChlorinatorSetpoints.erase(it);
		}
	}

	void DataHub::ShowReportedChlorinatorSetpoint(BodyOfWaterIds body, uint8_t percentage, SetpointClock::time_point now)
	{
		using namespace AuxillaryTraitsTypes;

		m_ThreadChecker.Check();
		const auto chlorinators = Chlorinators();
		if (chlorinators.empty())
		{
			return;
		}

		NoteChlorinatorSetpointReported(body, percentage);

		if (const auto it = m_ExpectedChlorinatorSetpoints.find(body); (m_ExpectedChlorinatorSetpoints.end() != it) && (now < it->second.until))
		{
			// The panel can round the target to a step of 5%, and that is the value to show.
			constexpr int PANEL_STEP{ 5 };
			it->second.is_old_value_reported = (std::abs(static_cast<int>(percentage) - static_cast<int>(it->second.percentage)) >= PANEL_STEP);
			if (it->second.is_old_value_reported)
			{
				LogDebug(Channel::Equipment, [body, percentage, target = it->second.percentage]() { return std::format("DataHub: the panel still reports {}% for the {} chlorinator; the app shows the new target {}%", percentage, magic_enum::enum_name(body), target); });
				return;
			}
		}

		auto& traits = chlorinators.front()->AuxillaryTraits;
		if (BodyOfWaterIds::Spa == body)
		{
			traits.Set(ChlorinatorSpaSetpointTrait{}, percentage);
		}
		else
		{
			traits.Set(ChlorinatorPoolSetpointTrait{}, percentage);
		}
		ConfirmChlorinatorSetpoint(body);
	}

	ChlorinatorGeneratingReason DataHub::ResolveChlorinatorGeneratingReason(const AuxillaryDevice& chlorinator) const
	{
		m_ThreadChecker.Check();
		using namespace AuxillaryTraitsTypes;

		ChlorinatorGeneratingContext context;

		if (auto generating = chlorinator.AuxillaryTraits.TryGet(GeneratingPercentageTrait{}); generating.has_value())
		{
			context.GeneratingPercent = static_cast<uint8_t>(generating.value());
		}

		if (auto health = chlorinator.AuxillaryTraits.TryGet(ChlorinatorHealthTrait{}); health.has_value())
		{
			context.Health = health.value();
		}

		context.SetpointPercent = ChlorinatorResolvedSetpoint(chlorinator);
		context.FilterPumpRunning = AnyFilterPumpRunning();

		return ResolveGeneratingReason(context);
	}

	nlohmann::json DataHub::ChlorinatorSnapshot() const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("DataHub::ChlorinatorSnapshot", std::source_location::current());

		m_ThreadChecker.Check();
		using namespace AuxillaryTraitsTypes;

		const auto chlorinators = Chlorinators();
		if (chlorinators.empty())
		{
			return nlohmann::json{};
		}

		const auto& device = chlorinators.front();
		nlohmann::json chlorinator;

		chlorinator["generating_percent"] = device->AuxillaryTraits.Has(GeneratingPercentageTrait{})
			? nlohmann::json(static_cast<uint8_t>(*(device->AuxillaryTraits[GeneratingPercentageTrait{}])))
			: nlohmann::json{};

		chlorinator["duty_cycle"] = device->AuxillaryTraits.Has(DutyCycleTrait{})
			? nlohmann::json(static_cast<uint8_t>(*(device->AuxillaryTraits[DutyCycleTrait{}])))
			: nlohmann::json{};

		chlorinator["status"] = device->AuxillaryTraits.Has(ChlorinatorStatusTrait{})
			? nlohmann::json(std::string{ magic_enum::enum_name(*(device->AuxillaryTraits[ChlorinatorStatusTrait{}])) })
			: nlohmann::json(std::string{ magic_enum::enum_name(ChlorinatorStatuses::Unknown) });

		chlorinator["health"] = device->AuxillaryTraits.Has(ChlorinatorHealthTrait{})
			? nlohmann::json(std::string{ magic_enum::enum_name(*(device->AuxillaryTraits[ChlorinatorHealthTrait{}])) })
			: nlohmann::json(std::string{ magic_enum::enum_name(ChlorinatorHealth::Unknown) });

		// Every health flag currently active simultaneously (the wire status byte is a true
		// bitfield, so e.g. low salt and high current can both be set at once). "health" above
		// remains the single worst-of-the-set value for backward compatibility; this carries the
		// full set. Falls back to ["Unknown"] to mirror "health"'s own Unknown fallback.
		{
			nlohmann::json health_flags = nlohmann::json::array();
			if (device->AuxillaryTraits.Has(ChlorinatorHealthFlagsTrait{}))
			{
				for (const auto flag : *(device->AuxillaryTraits[ChlorinatorHealthFlagsTrait{}]))
				{
					health_flags.push_back(std::string{ magic_enum::enum_name(flag) });
				}
			}
			else
			{
				health_flags.push_back(std::string{ magic_enum::enum_name(ChlorinatorHealth::Unknown) });
			}
			chlorinator["health_flags"] = std::move(health_flags);
		}

		// Configured Pool / Spa output setpoints (scraped from the Set AquaPure menu, or written
		// through by a command), distinct from generating_percent (the instantaneous output).
		const auto pool_setpoint = device->AuxillaryTraits.Has(ChlorinatorPoolSetpointTrait{})
			? std::optional<uint8_t>(static_cast<uint8_t>(*(device->AuxillaryTraits[ChlorinatorPoolSetpointTrait{}])))
			: std::nullopt;
		const auto spa_setpoint = device->AuxillaryTraits.Has(ChlorinatorSpaSetpointTrait{})
			? std::optional<uint8_t>(static_cast<uint8_t>(*(device->AuxillaryTraits[ChlorinatorSpaSetpointTrait{}])))
			: std::nullopt;

		chlorinator["pool_setpoint_percent"] = pool_setpoint.has_value() ? nlohmann::json(pool_setpoint.value()) : nlohmann::json{};
		chlorinator["spa_setpoint_percent"] = spa_setpoint.has_value() ? nlohmann::json(spa_setpoint.value()) : nlohmann::json{};

		// True while a shown setpoint is still the value restored from the equipment cache (what the
		// panel held when the app last ran) rather than one read from the panel or just commanded.
		chlorinator["setpoints_cached"] =
			(pool_setpoint.has_value() && m_ChlorinatorPoolSetpointCached) ||
			(spa_setpoint.has_value() && m_ChlorinatorSpaSetpointCached);

		// Headline target = the configured setpoint of whichever body is currently active,
		// falling back to the other body's value, then to the passive last-known generating %.
		const auto resolved_setpoint = ChlorinatorResolvedSetpoint(*device);
		chlorinator["setpoint_percent"] = resolved_setpoint.has_value() ? nlohmann::json(resolved_setpoint.value()) : nlohmann::json{};

		// WHY the cell is (or is not) producing; derived once here so the web UI, MQTT and Home
		// Assistant all tell the same story.
		chlorinator["generating_reason"] = std::string{ magic_enum::enum_name(ResolveChlorinatorGeneratingReason(*device)) };

		return chlorinator;
	}

	bool DataHub::PublishChlorinatorStateIfChanged()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("DataHub::PublishChlorinatorStateIfChanged", std::source_location::current());

		m_ThreadChecker.Check();
		auto snapshot = ChlorinatorSnapshot();

		if (m_LastPublishedChlorinator.has_value() && (*m_LastPublishedChlorinator == snapshot))
		{
			return false;
		}

		// First observation with no chlorinator discovered: there is nothing to tell clients
		// (they already render the absence), so record the baseline without emitting.
		const bool first_and_absent = !m_LastPublishedChlorinator.has_value() && snapshot.is_null();
		m_LastPublishedChlorinator = snapshot;

		if (first_and_absent)
		{
			return false;
		}

		EmitChemistryEvent([&snapshot](DataHub_ConfigEvent_Chemistry& update_event)
			{
				update_event.Chlorinator(snapshot);
			});

		return true;
	}

	void DataHub::SetSpaSwitchAssignment(uint8_t switch_number, uint8_t button_number, std::string_view function)
	{
		m_ThreadChecker.Check();
		m_SpaSwitchAssignments[std::make_pair(switch_number, button_number)] = function;
	}

	std::optional<std::string> DataHub::SpaSwitchAssignment(uint8_t switch_number, uint8_t button_number) const
	{
		m_ThreadChecker.Check();
		const auto it = m_SpaSwitchAssignments.find(std::make_pair(switch_number, button_number));
		if (it == m_SpaSwitchAssignments.end())
		{
			return std::nullopt;
		}
		return it->second;
	}

	const std::map<std::pair<uint8_t, uint8_t>, std::string>& DataHub::SpaSwitchAssignments() const
	{
		m_ThreadChecker.Check();
		return m_SpaSwitchAssignments;
	}

}
// namespace AqualinkAutomate::Kernel
