#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <format>
#include <optional>
#include <set>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <magic_enum/magic_enum.hpp>

#include "alerting/alert_monitor.h"
#include "devices/capabilities/comms_reporting.h"
#include "devices/capabilities/heater_reporting.h"
#include "interfaces/idevice.h"
#include "kernel/auxillary_devices/chlorinator_status.h"
#include "kernel/auxillary_devices/heater_status.h"
#include "kernel/auxillary_devices/pump_status.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"
#include "kernel/hub_locator.h"
#include "kernel/preferences_hub.h"
#include "kernel/statistics_hub.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Alerting
{
	namespace
	{
		std::int64_t SystemClockSeconds()
		{
			return std::chrono::duration_cast<std::chrono::seconds>(
				std::chrono::system_clock::now().time_since_epoch()).count();
		}

		// A genuine chlorinator FAULT (not a transient warning).  This condition
		// latches only on the hard-fault states; transient warnings are surfaced
		// by the separate chlorinator_warning condition below.
		constexpr bool IsChlorinatorFault(Kernel::ChlorinatorHealth health)
		{
			return health == Kernel::ChlorinatorHealth::Error_CheckPCB
				|| health == Kernel::ChlorinatorHealth::GeneralFault;
		}

		// Human-readable label for a hard-fault health state (used in the alert
		// detail so the log line / UI toast names the specific fault).
		constexpr std::string_view ChlorinatorFaultLabel(Kernel::ChlorinatorHealth health)
		{
			switch (health)
			{
			case Kernel::ChlorinatorHealth::Error_CheckPCB: return "Check PCB";
			case Kernel::ChlorinatorHealth::GeneralFault:   return "General fault";
			default:                                        return "Fault";
			}
		}

		// Maps a chlorinator health value to a human-readable WARNING label, or
		// std::nullopt when the value is not a warning (Ok / TurningOff / a hard
		// fault / Unknown).  This is the chlorinator-agnostic catalogue of the
		// cell warnings the AlertMonitor surfaces — every warning the device layer
		// can report, not just low salt.
		constexpr std::optional<std::string_view> ChlorinatorWarningLabel(Kernel::ChlorinatorHealth health)
		{
			using enum Kernel::ChlorinatorHealth;
			switch (health)
			{
			case Warning_NoFlow:         return "No flow";
			case Warning_LowSalt:        return "Low salt";
			case Warning_HighSalt:       return "High salt";
			case Warning_HighCurrent:    return "High current";
			case Warning_CleanCell:      return "Clean cell";
			case Warning_LowVoltage:     return "Low voltage";
			case Warning_LowTemperature: return "Low temperature";
			default:                     return std::nullopt;
			}
		}

		// Joins matched-condition labels for the alert detail text, e.g. "Low salt, High
		// current" when the wire status byte reports more than one warning at once.
		std::string JoinWithComma(const std::vector<std::string_view>& parts)
		{
			std::string joined;
			for (std::size_t i = 0; i < parts.size(); ++i)
			{
				if (i > 0)
				{
					joined += ", ";
				}
				joined += parts[i];
			}
			return joined;
		}
	}
	// unnamed namespace

	AlertMonitor::AlertMonitor(boost::asio::io_context& io_context, Kernel::HubLocator& hub_locator, const Options::Alerting::AlertingSettings& settings) :
		m_Settings(settings),
		m_DataHub(hub_locator.Find<Kernel::DataHub>()),
		m_EquipmentHub(hub_locator.Find<Kernel::EquipmentHub>()),
		m_StatisticsHub(hub_locator.Find<Kernel::StatisticsHub>()),
		m_PreferencesHub(hub_locator.Find<Kernel::PreferencesHub>()),
		m_Clock(SystemClockSeconds),
		m_CommsTimer(io_context)
	{
		// Seed the latch for every catalogue condition so transitions are detected
		// from a known (cleared) baseline.
		for (const auto& condition : AlertConditions)
		{
			m_Latched.try_emplace(std::string{ condition.key }, false);
		}
	}

	AlertMonitor::~AlertMonitor()
	{
		// Stop() cancels the asio timer, whose no-throw contract is not guaranteed
		// (steady_timer::cancel() can throw boost::system::system_error). A throwing
		// destructor would terminate (cpp:S1048), so swallow any failure. The diagnostic
		// logging can itself throw (std::format / sink write), so it is guarded too —
		// nothing, including the log call, may escape a destructor.
		try
		{
			Stop();
		}
		catch (const std::exception& ex)   // NOSONAR(cpp:S1181) — destructor boundary: nothing may escape a dtor (S1048)
		{
			try { LogDebug(Channel::Equipment, [&ex] { return std::format("AlertMonitor destructor: Stop() threw and was swallowed: {}", ex.what()); }); }
			catch (...) { /* the diagnostic log itself must not escape the destructor (cpp:S1048) */ }
		}
		catch (...)   // NOSONAR(cpp:S1181) — destructor boundary: nothing may escape a dtor (S1048)
		{
			try { LogDebug(Channel::Equipment, "AlertMonitor destructor: Stop() threw a non-std exception and was swallowed"); }
			catch (...) { /* the diagnostic log itself must not escape the destructor (cpp:S1048) */ }
		}
	}

	void AlertMonitor::AddSink(Sink sink)
	{
		if (sink)
		{
			m_Sinks.push_back(std::move(sink));
		}
	}

	void AlertMonitor::AddReminderSink(Sink sink)
	{
		if (sink)
		{
			m_ReminderSinks.push_back(std::move(sink));
		}
	}

	void AlertMonitor::Start()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::Start", std::source_location::current());

		if (m_Running)
		{
			return;
		}
		m_Running = true;

		if (m_DataHub)
		{
			m_DataHubConn = m_DataHub->ConfigUpdateSignal.connect(
				[this](const std::shared_ptr<Kernel::DataHub_ConfigEvent>&) { EvaluateAll(); });
			m_SystemStateConn = m_DataHub->SystemStateSignal.connect([this]() { EvaluateAll(); });
		}

		if (m_EquipmentHub)
		{
			m_EquipmentConn = m_EquipmentHub->EquipmentStatusChangeSignal.connect(
				[this](const std::shared_ptr<Kernel::EquipmentHub_SystemEvent>&) { EvaluateAll(); });
		}

		// Establish the comms baseline so a freshly-started monitor does not raise
		// serial_comms_loss until a full timeout has actually elapsed with no data.
		m_LastMessageCount = m_StatisticsHub ? m_StatisticsHub->TotalMessageCount() : 0;
		m_LastMessageChangeTs = m_Clock();
		m_HaveCommsBaseline = true;

		EvaluateAll();
		ScheduleCommsTimer();

		LogInfo(Channel::Equipment, "AlertMonitor started");
	}

	void AlertMonitor::Stop()
	{
		if (!m_Running)
		{
			return;
		}
		m_Running = false;

		m_DataHubConn.disconnect();
		m_SystemStateConn.disconnect();
		m_EquipmentConn.disconnect();

		m_CommsTimer.cancel();
	}

	void AlertMonitor::ScheduleCommsTimer()
	{
		if (!m_Running)
		{
			return;
		}

		// Re-evaluate often enough to detect a comms gap with low latency, without
		// busy-looping; bounded to [1s, 10s].
		const auto tick = std::chrono::seconds(std::max<std::uint32_t>(1, std::min<std::uint32_t>(m_Settings.comms_timeout_seconds, 10)));

		m_CommsTimer.expires_after(tick);
		m_CommsTimer.async_wait(
			[this](const boost::system::error_code& ec)
			{
				if (ec || !m_Running)
				{
					return;
				}
				EvaluateAll();
				ScheduleCommsTimer();
			});
	}

	void AlertMonitor::EvaluateAll()
	{
		EvaluateSaltLow();
		EvaluateChlorinatorWarning();
		EvaluateChlorinatorFault();
		EvaluateHeaterFault();
		EvaluateSpaNotWarming();
		EvaluateServiceMode();
		EvaluateTimeoutMode();
		EvaluateSerialCommsLoss();
		EvaluateTemperatureStale();
		EvaluateDeviceLostComms();
		EvaluateRepliesPaused();
		EvaluatePanelClock();
		EvaluateIAqualinkStuck();
		EvaluateReminders();
	}

	void AlertMonitor::EvaluateSaltLow()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluateSaltLow", std::source_location::current());

		// Read the threshold LIVE from preferences (seeded from the CLI at boot),
		// so a change via the preferences API takes effect without a restart.
		const std::uint32_t salt_low_ppm = m_PreferencesHub ? m_PreferencesHub->AlertSaltLowPpm : m_Settings.salt_low_ppm;

		if (salt_low_ppm == 0)
		{
			// 0 disables the salt check entirely, so an alert already raised must not stay on.
			if (IsRaised(ConditionKeys::SaltLow))
			{
				SetCondition(ConditionKeys::SaltLow, false, "Salt alert turned off");
			}
			return;
		}

		if (!m_DataHub)
		{
			return;
		}

		const double salt = m_DataHub->SaltLevel().value();

		// Salt of exactly 0 means "no sample yet" — never raise on absent data.
		if (salt <= 0.0)
		{
			return;
		}

		const auto threshold = static_cast<double>(salt_low_ppm);
		const bool currently_raised = IsRaised(ConditionKeys::SaltLow);

		// Hysteresis: raise below the threshold, clear only once back above
		// threshold + 100 ppm so a reading hovering at the boundary cannot flap.
		if (!currently_raised && salt < threshold)
		{
			SetCondition(ConditionKeys::SaltLow, true,
				std::format("Salt {:.0f} ppm below threshold {:.0f} ppm", salt, threshold),
				{ { "salt_ppm", std::round(salt) }, { "threshold_ppm", threshold } });
		}
		else if (currently_raised && salt >= (threshold + 100.0))
		{
			SetCondition(ConditionKeys::SaltLow, false,
				std::format("Salt {:.0f} ppm recovered above {:.0f} ppm", salt, threshold + 100.0),
				{ { "salt_ppm", std::round(salt) }, { "threshold_ppm", threshold + 100.0 } });
		}
	}

	void AlertMonitor::EvaluateChlorinatorWarning()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluateChlorinatorWarning", std::source_location::current());

		if (!m_DataHub)
		{
			return;
		}

		auto chlorinators = m_DataHub->Chlorinators();
		if (chlorinators.empty())
		{
			// No chlorinator discovered -> clear any latched warning.
			SetCondition(ConditionKeys::ChlorinatorWarning, false, "No chlorinator present");
			return;
		}

		// The wire status byte is a true bitfield, so more than one warning can be active
		// simultaneously (e.g. low salt and high current together). Collect every
		// currently-active flag that is a warning, rather than checking a single value.
		auto flags = chlorinators.front()->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::ChlorinatorHealthFlagsTrait{});
		std::vector<std::string_view> labels;
		nlohmann::json matched_flags = nlohmann::json::array();
		if (flags.has_value())
		{
			for (const auto flag : flags.value())
			{
				if (auto label = ChlorinatorWarningLabel(flag); label.has_value())
				{
					labels.push_back(label.value());
					matched_flags.push_back(std::string(magic_enum::enum_name(flag)));
				}
			}
		}

		const bool warning = !labels.empty();

		nlohmann::json params = nlohmann::json::object();
		if (warning)
		{
			// "health" names the first matched warning (std::set iteration is a stable
			// enum-declaration order), so it always agrees with the detail text below -
			// even when a fault is ALSO active simultaneously and would otherwise be a
			// more "severe" but unrelated value here. "health_flags" carries every one.
			params["health"] = matched_flags.front();
			params["health_flags"] = matched_flags;
		}

		// Raise while the cell is reporting any warning, naming every active one in the
		// detail so the log line / UI toast is actionable.  The health traits are
		// dwell-smoothed together at the device layer, so this does not flap when the
		// cell sits on a boundary.
		SetCondition(ConditionKeys::ChlorinatorWarning, warning,
			warning ? std::format("Chlorinator warning: {}", JoinWithComma(labels)) : "Chlorinator health OK",
			params);
	}

	void AlertMonitor::EvaluateChlorinatorFault()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluateChlorinatorFault", std::source_location::current());

		if (!m_DataHub)
		{
			return;
		}

		auto chlorinators = m_DataHub->Chlorinators();
		if (chlorinators.empty())
		{
			// No chlorinator discovered -> clear any latched fault.
			SetCondition(ConditionKeys::ChlorinatorFault, false, "No chlorinator present");
			return;
		}

		// As above: the wire status byte is a true bitfield, so a hard fault can be active
		// alongside one or more warnings (e.g. a check-PCB fault and a low-salt warning at
		// once) - collect every currently-active flag that is a hard fault.
		auto flags = chlorinators.front()->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::ChlorinatorHealthFlagsTrait{});
		std::vector<std::string_view> labels;
		nlohmann::json matched_flags = nlohmann::json::array();
		if (flags.has_value())
		{
			for (const auto flag : flags.value())
			{
				if (IsChlorinatorFault(flag))
				{
					labels.push_back(ChlorinatorFaultLabel(flag));
					matched_flags.push_back(std::string(magic_enum::enum_name(flag)));
				}
			}
		}

		const bool fault = !labels.empty();

		nlohmann::json params = nlohmann::json::object();
		if (fault)
		{
			params["health"] = matched_flags.front();
			params["health_flags"] = matched_flags;
		}

		SetCondition(ConditionKeys::ChlorinatorFault, fault,
			fault ? std::format("Chlorinator fault: {}", JoinWithComma(labels)) : "Chlorinator health OK",
			params);
	}

	void AlertMonitor::EvaluateHeaterFault()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluateHeaterFault", std::source_location::current());

		using namespace Devices::Capabilities;

		if (!m_EquipmentHub)
		{
			return;
		}

		const std::int64_t now = m_Clock();
		std::set<std::string, std::less<>> faulty_ids;
		bool changed = false;

		// The heaters are read from the devices on the bus, not from the heater entries of the
		// panel, because the panel does not always have an entry for a heater that reports.
		m_EquipmentHub->ForEachDevice([&](const Interfaces::IDevice& device)
			{
				const auto* comms = dynamic_cast<const CommsReporting*>(&device);
				const auto* heater = dynamic_cast<const HeaterReporting*>(&device);
				if ((nullptr == comms) || (nullptr == heater))
				{
					return;
				}

				auto id = comms->CommsBusId();
				auto it = m_FaultyHeaters.find(id);

				const auto& report = heater->Report();
				if (!report.has_value())
				{
					// The heater is silent, so nothing is known about its faults now. An alert that is
					// already raised stays, because silence does not show that the fault is gone.
					if ((it != m_FaultyHeaters.end()) && it->second.alerted)
					{
						faulty_ids.insert(std::move(id));
					}
					return;
				}

				if (report->Faults.empty())
				{
					return;
				}

				if (it == m_FaultyHeaters.end())
				{
					it = m_FaultyHeaters.try_emplace(id, FaultyHeater{ heater->IsHeatPump(), report->Faults, now, false }).first;
				}

				if (it->second.faults != report->Faults)
				{
					it->second.faults = report->Faults;
					changed = changed || it->second.alerted;
				}

				if (!it->second.alerted && ((now - it->second.faulty_since) >= HEATER_FAULT_DELAY_SECONDS))
				{
					it->second.alerted = true;
					changed = true;
				}

				faulty_ids.insert(std::move(id));
			});

		std::erase_if(m_FaultyHeaters, [&](const auto& entry)
			{
				if (faulty_ids.contains(entry.first))
				{
					return false;
				}
				changed = changed || entry.second.alerted;
				return true;
			});

		if (!changed)
		{
			return;
		}

		std::string detail;
		nlohmann::json heaters = nlohmann::json::array();
		for (const auto& [id, heater] : m_FaultyHeaters)
		{
			if (!heater.alerted)
			{
				continue;
			}

			std::vector<std::string_view> names;
			nlohmann::json faults = nlohmann::json::array();
			for (const auto fault : heater.faults)
			{
				names.push_back(Kernel::HeaterFaultName(fault));
				faults.push_back(std::string{ magic_enum::enum_name(fault) });
			}

			detail += std::format("{}{} ({}): {}", detail.empty() ? "" : "; ", heater.is_heat_pump ? "Heat pump" : "Heater", id, JoinWithComma(names));
			heaters.push_back({ { "kind", heater.is_heat_pump ? "heat_pump" : "heater" }, { "id", id }, { "faults", std::move(faults) } });
		}

		if (heaters.empty())
		{
			SetCondition(ConditionKeys::HeaterFault, false, "No heater reports a fault");
			return;
		}

		SetOrRepeatCondition(ConditionKeys::HeaterFault, std::move(detail), { { "heaters", std::move(heaters) } });
	}

	bool AlertMonitor::IsSpaHeating() const
	{
		using namespace Kernel::AuxillaryTraitsTypes;

		// With separate equipment, the spa has its own pump.
		const bool is_water_moving = m_DataHub->HasSeparateEquipment()
			? (true == m_DataHub->IsBodyPumpRunning(Kernel::BodyOfWaterIds::Spa))
			: m_DataHub->SpaMode();

		return is_water_moving && std::ranges::any_of(m_DataHub->Heaters(), [](const auto& heater)
			{
				return (Kernel::BodyOfWaterIds::Spa == heater->AuxillaryTraits.TryGet(BodyOfWaterTrait{}))
					&& (Kernel::HeaterStatuses::Heating == heater->AuxillaryTraits.TryGet(HeaterStatusTrait{}));
			});
	}

	void AlertMonitor::EvaluateSpaNotWarming()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluateSpaNotWarming", std::source_location::current());

		if (!m_DataHub)
		{
			return;
		}

		const auto temperature = m_DataHub->SpaTemp();
		const auto set_point = m_DataHub->SpaTempSetpoint();

		// An old reading tells nothing about the water now; temperature_stale reports that.
		if (!IsSpaHeating() || !temperature.has_value() || m_DataHub->SpaTempIsStale())
		{
			m_SpaWarming.reset();
			SetCondition(ConditionKeys::SpaNotWarming, false, "The spa heater does not run");
			return;
		}

		const double celsius = temperature->InCelsius().value();
		if (set_point.has_value() && (celsius >= (set_point->InCelsius().value() - SPA_READY_MARGIN_CELSIUS)))
		{
			m_SpaWarming.reset();
			SetCondition(ConditionKeys::SpaNotWarming, false, "The spa is warm");
			return;
		}

		const std::int64_t now = m_Clock();
		if (!m_SpaWarming.has_value() || (celsius >= (m_SpaWarming->celsius + SPA_WARMING_RISE_CELSIUS)))
		{
			m_SpaWarming = SpaWarming{ celsius, now };
			SetCondition(ConditionKeys::SpaNotWarming, false, "The spa becomes warmer");
			return;
		}

		// Hot water from the pipes reaches the sensor first. Measure the rise from the lowest
		// reading, or the spa would seem to stay cold until it is warmer than that water.
		m_SpaWarming->celsius = std::min(m_SpaWarming->celsius, celsius);

		if ((now - m_SpaWarming->since) >= SPA_WARMING_SECONDS)
		{
			constexpr auto MINUTES = SPA_WARMING_SECONDS / 60;
			SetCondition(ConditionKeys::SpaNotWarming, true,
				std::format("The spa heater is on, but the water did not become warmer in {} minutes", MINUTES),
				{ { "minutes", MINUTES } });
		}
	}

	void AlertMonitor::EvaluateServiceMode()
	{
		if (!m_DataHub)
		{
			return;
		}

		const bool in_service = (m_DataHub->Mode() == Kernel::EquipmentMode::Service);
		SetCondition(ConditionKeys::ServiceMode, in_service,
			in_service ? "Controller is in Service mode" : "Controller left Service mode",
			in_service ? nlohmann::json{ { "mode", "Service" } } : nlohmann::json::object());
	}

	void AlertMonitor::EvaluateTimeoutMode()
	{
		if (!m_DataHub)
		{
			return;
		}

		const bool in_timeout = (m_DataHub->Mode() == Kernel::EquipmentMode::TimeOut);
		SetCondition(ConditionKeys::TimeoutMode, in_timeout,
			in_timeout ? "Controller is in Timeout mode" : "Controller left Timeout mode",
			in_timeout ? nlohmann::json{ { "mode", "TimeOut" } } : nlohmann::json::object());
	}

	void AlertMonitor::EvaluateRepliesPaused()
	{
		if (!m_DataHub)
		{
			return;
		}

		const auto& paused_for = m_DataHub->RepliesPausedFor;
		SetCondition(ConditionKeys::RepliesPaused, paused_for.has_value(),
			paused_for.has_value()
				? std::format("The app sends no commands for {} s, because its replies reached the panel too late", paused_for->count())
				: "The app sends commands again",
			paused_for.has_value() ? nlohmann::json{ { "seconds", paused_for->count() } } : nlohmann::json::object());
	}

	void AlertMonitor::EvaluatePanelClock()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluatePanelClock", std::source_location::current());

		if (!m_DataHub)
		{
			return;
		}

		const std::int64_t now = m_Clock();
		const auto difference = m_DataHub->PanelClockDifference();
		if (!difference.has_value() || (now - std::chrono::system_clock::to_time_t(m_DataHub->PanelClock->ReadAt)) > PANEL_CLOCK_MAX_AGE_SECONDS)
		{
			// Nothing is known about the clock now, so the alert keeps its state.
			m_PanelClockWrongSince.reset();
			return;
		}

		const auto& clock = m_DataHub->PanelClock.value();
		const auto size = std::chrono::abs(difference.value());

		if (IsRaised(ConditionKeys::PanelClockWrong))
		{
			if (size <= PANEL_CLOCK_CLEAR_DIFFERENCE)
			{
				SetCondition(ConditionKeys::PanelClockWrong, false, "The panel clock agrees with the local time");
			}
			return;
		}

		if (size < PANEL_CLOCK_RAISE_DIFFERENCE)
		{
			m_PanelClockWrongSince.reset();
			return;
		}

		if (!m_PanelClockWrongSince.has_value())
		{
			m_PanelClockWrongSince = now;
		}

		if ((now - m_PanelClockWrongSince.value()) < PANEL_CLOCK_GRACE_SECONDS)
		{
			return;
		}

		m_PanelClockWrongSince.reset();
		const auto panel_time = std::format("{:%Y-%m-%d %H:%M}", clock.PanelTime);
		const auto local_time = std::format("{:%Y-%m-%d %H:%M}", clock.LocalTime);
		SetCondition(ConditionKeys::PanelClockWrong, true,
			std::format("The panel clock showed {}, but the local time was {}. Programs in the panel start at the wrong time", panel_time, local_time),
			{ { "panel_time", panel_time }, { "local_time", local_time }, { "difference_minutes", difference->count() } });
	}

	void AlertMonitor::EvaluateIAqualinkStuck()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluateIAqualinkStuck", std::source_location::current());

		if (!m_DataHub)
		{
			return;
		}

		if (!m_DataHub->IsIAqualinkStuckInService())
		{
			m_IAqualinkStuckSince.reset();
			SetCondition(ConditionKeys::IAqualinkStuck, false, "The panel no longer shows service mode to the iAqualink");
			return;
		}

		const std::int64_t now = m_Clock();
		if (!m_IAqualinkStuckSince.has_value())
		{
			m_IAqualinkStuckSince = now;
		}

		if ((now - m_IAqualinkStuckSince.value()) >= IAQUALINK_STUCK_DELAY_SECONDS)
		{
			SetCondition(ConditionKeys::IAqualinkStuck, true, "The panel still shows service mode to the iAqualink, so the iAqualink app can show old values. Set the panel to Service, then to Timeout, and then to Auto. Wait 15 seconds in each mode. This switches the equipment off");
		}
	}

	void AlertMonitor::EvaluateSerialCommsLoss()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluateSerialCommsLoss", std::source_location::current());

		if (!m_StatisticsHub || !m_HaveCommsBaseline)
		{
			return;
		}

		const std::uint64_t count = m_StatisticsHub->TotalMessageCount();
		const std::int64_t now = m_Clock();

		// Read the timeout LIVE from preferences (seeded from the CLI at boot).
		const std::uint32_t comms_timeout = m_PreferencesHub ? m_PreferencesHub->AlertCommsTimeoutSeconds : m_Settings.comms_timeout_seconds;

		if (count != m_LastMessageCount)
		{
			// Fresh traffic -> note the time and clear any latched loss.
			m_LastMessageCount = count;
			m_LastMessageChangeTs = now;
			SetCondition(ConditionKeys::SerialCommsLoss, false, "Serial traffic resumed");
			return;
		}

		if ((now - m_LastMessageChangeTs) >= static_cast<std::int64_t>(comms_timeout))
		{
			SetCondition(ConditionKeys::SerialCommsLoss, true,
				std::format("No protocol message decoded for {} s", comms_timeout),
				{ { "timeout_seconds", comms_timeout } });
		}
	}

	void AlertMonitor::EvaluateTemperatureStale()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluateTemperatureStale", std::source_location::current());

		if (!m_DataHub)
		{
			return;
		}

		// A water temperature going stale is EXPECTED while the pump is off (no flow
		// past the sensor) — the UI ages the reading quietly and no alert is raised.
		// While the pump IS running the active body's sensor should be reporting, so
		// a reading older than the staleness threshold suggests something is wrong
		// (sensor fault, decode gap, wiring).
		bool pump_running = IsFilterPumpRunning();

		// The active body is the one the pump circulates — the only body whose sensor
		// can report.  *IsStale() is pure age and false for a never-set reading, so a
		// fresh boot with no reading yet does not raise (serial_comms_loss covers total
		// silence).
		bool spa_active = m_DataHub->SpaMode();
		bool is_stale = spa_active ? m_DataHub->SpaTempIsStale() : m_DataHub->PoolTempIsStale();

		if (m_DataHub->HasSeparateEquipment())
		{
			// Each body has its own pump, and both sensors can report at the same time.
			const bool is_pool_stale = (true == m_DataHub->IsBodyPumpRunning(Kernel::BodyOfWaterIds::Pool)) && m_DataHub->PoolTempIsStale();
			const bool is_spa_stale = (true == m_DataHub->IsBodyPumpRunning(Kernel::BodyOfWaterIds::Spa)) && m_DataHub->SpaTempIsStale();
			pump_running = is_pool_stale || is_spa_stale;
			is_stale = pump_running;
			spa_active = is_spa_stale && !is_pool_stale;
		}

		// The last reading is always old when the pump starts, and the next one needs some seconds.
		// Without a delay, each hourly temperature check of the panel raises this alert.
		if (!pump_running || !is_stale)
		{
			m_TemperatureStaleSince.reset();
		}
		else if (!m_TemperatureStaleSince.has_value())
		{
			m_TemperatureStaleSince = m_Clock();
		}
		const bool raised = m_TemperatureStaleSince.has_value() && ((m_Clock() - m_TemperatureStaleSince.value()) >= TEMPERATURE_STALE_DELAY_SECONDS);
		const auto threshold_seconds = m_DataHub->TemperatureStalenessThreshold.count();
		const std::string_view body = spa_active ? "spa" : "pool";

		SetCondition(ConditionKeys::TemperatureStale, raised,
			raised
				? std::format("No fresh {} temperature for over {} s while the pump is running", body, threshold_seconds)
				: "Water temperature reporting is fresh",
			raised
				? nlohmann::json{ { "body", body }, { "threshold_seconds", threshold_seconds } }
				: nlohmann::json::object());
	}

	bool AlertMonitor::IsFilterPumpRunning() const
	{
		if (!m_DataHub)
		{
			return false;
		}

		for (const auto& pump : m_DataHub->FilterPumps())
		{
			auto status = pump->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::PumpStatusTrait{});
			if (status.has_value() && Kernel::PumpStatuses::Running == status.value())
			{
				return true;
			}
		}

		return false;
	}

	bool AlertMonitor::IsWholeBusQuiet() const
	{
		if (IsRaised(ConditionKeys::SerialCommsLoss))
		{
			return true;
		}

		// The serial_comms_loss timeout is configurable and can be longer than the
		// device grace period, so do not rely on that alert alone.
		return m_HaveCommsBaseline && ((m_Clock() - m_LastMessageChangeTs) >= BUS_QUIET_SECONDS);
	}

	void AlertMonitor::EvaluateDeviceLostComms()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluateDeviceLostComms", std::source_location::current());

		using namespace Devices::Capabilities;

		if (!m_EquipmentHub)
		{
			return;
		}

		if (IsWholeBusQuiet())
		{
			// Every device is silent together: serial_comms_loss reports that. Keep the
			// devices that are already alerted, and restart the grace period of the rest
			// so that each one has time to reply once traffic resumes.
			std::erase_if(m_SilentDevices, [](const auto& entry) { return !entry.second.alerted; });
			return;
		}

		const std::int64_t now = m_Clock();
		// With separate equipment, it is not known which pump gives the device its power or its flow.
		const bool pump_running = m_DataHub && m_DataHub->HasSeparateEquipment()
			? (true == m_DataHub->IsBodyPumpRunning(Kernel::BodyOfWaterIds::Pool)) && (true == m_DataHub->IsBodyPumpRunning(Kernel::BodyOfWaterIds::Spa))
			: IsFilterPumpRunning();

		std::set<std::string, std::less<>> silent_keys;
		bool changed = false;

		m_EquipmentHub->ForEachDevice([&](const Interfaces::IDevice& device)
			{
				const auto* reporting = dynamic_cast<const CommsReporting*>(&device);
				if ((nullptr == reporting) || (CommsState::Lost != reporting->Comms()))
				{
					return;
				}

				const auto kind = reporting->CommsKind();
				auto key = std::format("{}@{}", CommsDeviceKindKey(kind), reporting->CommsBusId());
				auto it = m_SilentDevices.find(key);

				// Some equipment loses power with the filter pump, so its silence counts only
				// while the pump runs. A device that is already alerted stays alerted until it
				// replies; otherwise the alert would clear and return each time the pump cycles.
				const bool alerted = (it != m_SilentDevices.end()) && it->second.alerted;
				if (!alerted && MayBeSilentWithoutFilterPump(kind) && !pump_running)
				{
					return;
				}

				if (it == m_SilentDevices.end())
				{
					it = m_SilentDevices.try_emplace(key, SilentDevice{ std::string{ CommsDeviceKindKey(kind) }, std::string{ CommsDeviceKindName(kind) }, reporting->CommsBusId(), now, false }).first;
				}

				if (!it->second.alerted && ((now - it->second.silent_since) >= DEVICE_COMMS_GRACE_SECONDS))
				{
					it->second.alerted = true;
					changed = true;
				}

				silent_keys.insert(std::move(key));
			});

		// Forget the devices that replied, or whose silence no longer counts.
		std::erase_if(m_SilentDevices, [&](const auto& entry)
			{
				if (silent_keys.contains(entry.first))
				{
					return false;
				}
				changed = changed || entry.second.alerted;
				return true;
			});

		if (!changed)
		{
			return;
		}

		std::string names;
		nlohmann::json devices = nlohmann::json::array();
		for (const auto& [key, device] : m_SilentDevices)
		{
			if (!device.alerted)
			{
				continue;
			}
			names += std::format("{}{} ({})", names.empty() ? "" : ", ", device.name, device.id);
			devices.push_back({ { "kind", device.kind }, { "id", device.id } });
		}

		if (devices.empty())
		{
			SetCondition(ConditionKeys::DeviceLostComms, false, "All devices are responding");
			return;
		}

		SetOrRepeatCondition(ConditionKeys::DeviceLostComms, std::format("No reply from: {}", names), { { "devices", std::move(devices) } });
	}

	void AlertMonitor::SetOrRepeatCondition(std::string_view key, std::string detail, nlohmann::json params)
	{
		if (IsRaised(key))
		{
			// Already raised, but the list in the detail changed: publish the new list.
			EmitTransition(key, true, std::move(detail), std::move(params));
		}
		else
		{
			SetCondition(key, true, std::move(detail), std::move(params));
		}
	}

	void AlertMonitor::SetCondition(std::string_view key, bool raised, std::string detail, nlohmann::json params)
	{
		auto it = m_Latched.find(key);
		if (it == m_Latched.end())
		{
			it = m_Latched.try_emplace(std::string{ key }, false).first;
		}

		if (it->second == raised)
		{
			// No edge -> no transition.
			return;
		}

		it->second = raised;
		EmitTransition(key, raised, std::move(detail), std::move(params));
	}

	void AlertMonitor::EmitTransition(std::string_view key, bool raised, std::string detail, nlohmann::json params)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EmitTransition", std::source_location::current());

		AlertTransition transition{ std::string{ key }, raised, m_Clock(), std::move(detail), std::move(params) };

		LogInfo(Channel::Equipment, [&transition, &raised] { return std::format("Alert {} {}: {}", transition.condition, raised ? "RAISED" : "cleared", transition.detail); });

		if (raised)
		{
			m_RaisedAlerts.insert_or_assign(transition.condition, RaisedAlert{ transition, transition.ts });
		}
		else
		{
			m_RaisedAlerts.erase(transition.condition);
		}

		for (const auto& sink : m_Sinks)
		{
			sink(transition);
		}
	}

	void AlertMonitor::EvaluateReminders()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AlertMonitor::EvaluateReminders", std::source_location::current());

		const std::int64_t repeat_seconds = static_cast<std::int64_t>(m_PreferencesHub ? m_PreferencesHub->AlertWebhookRepeatHours : m_Settings.webhook_repeat_hours) * 3600;
		if (0 == repeat_seconds)
		{
			return;
		}

		const std::int64_t now = m_Clock();
		for (auto& [condition, alert] : m_RaisedAlerts)
		{
			if ((now - alert.last_sent) < repeat_seconds)
			{
				continue;
			}
			alert.last_sent = now;

			AlertTransition reminder = alert.transition;
			reminder.reminder = true;
			for (const auto& sink : m_ReminderSinks)
			{
				sink(reminder);
			}
		}
	}

	bool AlertMonitor::IsRaised(std::string_view condition) const
	{
		auto it = m_Latched.find(condition);
		return it != m_Latched.end() && it->second;
	}

	bool AlertMonitor::IsPanelConnected()
	{
		// Latched, so the counters are only summed until the first message arrives.
		if (!m_HaveSeenTraffic)
		{
			m_HaveSeenTraffic = m_StatisticsHub && m_StatisticsHub->TotalMessageCount() > 0;
		}

		return m_HaveSeenTraffic && !IsRaised(ConditionKeys::SerialCommsLoss);
	}

	nlohmann::json AlertMonitor::BuildStateJson() const
	{
		nlohmann::json state = nlohmann::json::object();
		for (const auto& condition : AlertConditions)
		{
			state[std::string{ condition.key }] = IsRaised(condition.key) ? "true" : "false";
		}
		return state;
	}

}
// namespace AqualinkAutomate::Alerting
