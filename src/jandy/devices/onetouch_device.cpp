#include <algorithm>
#include <functional>
#include <source_location>
#include <utility>

#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include "logging/logging.h"
#include "auxillaries/jandy_auxillary_span.h"
#include "auxillaries/jandy_auxillary_traits_types.h"
#include "devices/device_status.h"
#include "devices/onetouch_device.h"
#include "devices/onetouch/onetouch_chemlink_goal.h"
#include "devices/onetouch/onetouch_freeze_goal.h"
#include "devices/onetouch/onetouch_goals.h"
#include "devices/onetouch/onetouch_schedule_parser.h"
#include "devices/onetouch/onetouch_scraper.h"
#include "devices/onetouch/onetouch_spa_link_goal.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "formatters/jandy_device_formatters.h"
#include "kernel/body_of_water.h"
#include "kernel/body_of_water_ids.h"
#include "kernel/device_graph/device_names.h"
#include "kernel/system_boards.h"
#include "navigation/onetouch_menu_model.h"
#include "navigation/visit_policies.h"
#include "platform/system_clock_sync.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "scheduling/promotion_constraints.h"
#include "startup/jandy_panel_features.h"
#include "utility/case_insensitive_comparision.h"
#include "utility/jandy_equipment_validator.h"
#include "utility/jandy_pool_configuration_decoder.h"
#include "utility/screen_data_page_processor.h"
#include "utility/spa_switch_assignment.h"
#include "utility/string_manipulation.h"

using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Messages;
using namespace AqualinkAutomate::Profiling;

namespace AqualinkAutomate::Devices
{

	OneTouchDevice::OneTouchDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator, bool is_emulated) :
		JandyController(device_id, hub_locator),
		Capabilities::Restartable(ONETOUCH_TIMEOUT_DURATION),
		Capabilities::Screen(ONETOUCH_PAGE_LINES),
		Capabilities::Emulated(is_emulated),
		m_MenuModel(Navigation::CreateOneTouchMenuModel()),
		m_Navigator(std::make_unique<Navigation::Navigator>(m_MenuModel)),
		m_SpiderEngine(std::make_unique<Navigation::SpiderEngine>(m_MenuModel, *m_Navigator)),
		m_ProfilingDomain(Factory::ProfilingUnitFactory::Instance().CreateDomain("OneTouchDevice"))
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::OneTouchDevice", std::source_location::current());

		LogInfo(Channel::Devices, std::format("Creating OneTouchDevice: device_id={}, emulated={}, timeout={}s", *device_id, is_emulated, ONETOUCH_TIMEOUT_DURATION.count()));

		m_ProfilingDomain->Start();

		// The read path (page + status processors, panel-config decode, controller-schedule
		// accumulation) lives in the OneTouchScraper collaborator. Build it with the shared DataHub
		// and the (optional) controller-schedule store, then register its processors into the Screen
		// capability - each processor closure is bound to the scraper.
		m_ScheduleStore = hub_locator.TryFind<Scheduling::ControllerScheduleStore>();
		m_Scraper = std::make_unique<OneTouchScraper>(device_id, m_DataHub, m_ScheduleStore, m_PreferencesHub);
		PageProcessors(m_Scraper->MakeProcessors());
		LogTrace(Channel::Devices, [&] { return std::format("OneTouch ({}): Registered {} page processors for OneTouchDevice", DeviceId(), PageProcessors().size()); });

		LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Registering OneTouchDevice message slot handlers", DeviceId()); });
		m_SlotManager.RegisterSlot_FilterByDeviceId<JandyMessage_MessageLong>(std::bind_front(&OneTouchMessageRouter::Slot_OneTouch_MessageLong, &m_Router), (*device_id)());
		m_SlotManager.RegisterSlot_FilterByDeviceId<JandyMessage_Probe>(std::bind_front(&OneTouchMessageRouter::Slot_OneTouch_Probe, &m_Router), (*device_id)());
		m_SlotManager.RegisterSlot_FilterByDeviceId<JandyMessage_Status>(std::bind_front(&OneTouchMessageRouter::Slot_OneTouch_Status, &m_Router), (*device_id)());
		m_SlotManager.RegisterSlot_FilterByDeviceId<PDAMessage_Clear>(std::bind_front(&OneTouchMessageRouter::Slot_OneTouch_Clear, &m_Router), (*device_id)());
		m_SlotManager.RegisterSlot_FilterByDeviceId<PDAMessage_Highlight>(std::bind_front(&OneTouchMessageRouter::Slot_OneTouch_Highlight, &m_Router), (*device_id)());
		m_SlotManager.RegisterSlot_FilterByDeviceId<PDAMessage_HighlightChars>(std::bind_front(&OneTouchMessageRouter::Slot_OneTouch_HighlightChars, &m_Router), (*device_id)());
		m_SlotManager.RegisterSlot_FilterByDeviceId<PDAMessage_ShiftLines>(std::bind_front(&OneTouchMessageRouter::Slot_OneTouch_ShiftLines, &m_Router), (*device_id)());
		m_SlotManager.RegisterSlot_FilterByDeviceId<JandyMessage_DisplayUpdate>(std::bind_front(&OneTouchMessageRouter::Slot_OneTouch_DisplayUpdate, &m_Router), (*device_id)());
		m_SlotManager.RegisterSlot_FilterByDeviceId<JandyMessage_Unknown>(std::bind_front(&OneTouchMessageRouter::Slot_OneTouch_Unknown, &m_Router), (*device_id)());

		if (!IsEmulated())
		{
			LogTrace(Channel::Devices, [&] { return std::format("OneTouch ({}): Registering ACK handler for non-emulated device", DeviceId()); });
			m_SlotManager.RegisterSlot_FilterByDeviceId<JandyMessage_Ack>(std::bind_front(&OneTouchMessageRouter::Slot_OneTouch_Ack, &m_Router), (*device_id)());
		}

		// NOTE: this device does NOT self-register as an IEquipmentDiscoveryController -- the
		// caller that constructs it (MakeEmulatedDevice / the primary emulation start-up path)
		// does that externally, once the object is fully built, mirroring how IRecordingController
		// is registered in aqualink-automate.cpp. Registering from inside this constructor (the
		// original design) reproducibly crashed unit tests that construct this class -- a
		// static_cast<IEquipmentDiscoveryController*>(this) shared_ptr alias, taken this early in
		// a 12-base multiply-inherited object, corrupted the heap in a way that only surfaced
		// later in the same test process. Registering post-construction from outside sidesteps it.

		LogInfo(Channel::Devices, std::format("OneTouch ({}): OneTouchDevice construction complete - device ready", DeviceId()));
	}

	OneTouchDevice::~OneTouchDevice()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::~OneTouchDevice", std::source_location::current());

		// The end-of-life logs format strings (std::format can throw) and the
		// profiling domain teardown reaches into a backend; a destructor must not let
		// any of that escape (cpp:S1048), so the whole sequence is guarded.
		try
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): Destroying OneTouchDevice: final state was {}", DeviceId(), magic_enum::enum_name(m_OpState)));

			m_ProfilingDomain->End();

			LogTrace(Channel::Devices, [&] { return std::format("OneTouch ({}): OneTouchDevice destruction complete", DeviceId()); });
		}
		catch (...)   // NOSONAR(cpp:S1181) — destructor boundary: nothing may escape a dtor (S1048)
		{
			// Swallow — nothing may escape a destructor.
		}
	}

	bool OneTouchDevice::RequestFullRediscovery()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::RequestFullRediscovery", std::source_location::current());

		if (!m_SpiderEngine || (Navigation::SpiderEngine::State::Idle != m_SpiderEngine->GetState()) || !IsEmulationActive())
		{
			LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Rediscovery requested but refused; a crawl is already in progress or the device is not actively emulating", DeviceId()); });
			return false;
		}

		m_LastRediscoveryClearedCount = Auxillaries::ClearAutoDetectedAuxillaries(
			m_DataHub->Devices,
			m_PreferencesHub ? m_PreferencesHub->AuxPresenceOverrides : nlohmann::json::object());

		// Put the decoded panel-model facts back to Unknown so AuxillaryModelSpan returns to its
		// documented "unknown -> permissive" state until the fresh crawl's REV-page visit
		// re-establishes them (DecodePanelConfiguration), rather than pruning/creating against
		// stale model facts mid-rediscovery.
		m_DataHub->ExpectedAuxillaryCount = 0;
		m_DataHub->ExpectedPowerCenterCount = 0;
		m_DataHub->SystemBoard = Kernel::SystemBoards::Unknown;
		m_DataHub->EquipmentValidationResult.reset();

		LogInfo(Channel::Devices, std::format("OneTouch ({}): Rediscovery requested via diagnostics; cleared {} auxillary device(s), starting a fresh full-discovery crawl",
			DeviceId(), m_LastRediscoveryClearedCount));

		// Identical policy/callback shape to the startup crawl (Scraping_ProcessStep_StartUp).
		auto policy = std::make_unique<Navigation::FullDiscoveryVisitPolicy>(
			[this](Navigation::PageId page, [[maybe_unused]] const Utility::ScreenDataPage& content)
			{
				LogDebug(Channel::Scraping, [&] { return std::format("OneTouch ({}): SpiderEngine visited page {}", DeviceId(), std::to_underlying(page)); });
			},
			[this]()
			{
				LogInfo(Channel::Scraping, std::format("OneTouch ({}): SpiderEngine rediscovery crawl complete", DeviceId()));
			},
			false,
			[this](const Navigation::MenuEdge& edge) { return !m_DataHub || OneTouch::PanelCanHaveAuxRow(*m_DataHub, edge); });
		m_SpiderEngine->StartCrawl(std::move(policy));

		return true;
	}

	Interfaces::IEquipmentDiscoveryController::DiscoveryStatusSnapshot OneTouchDevice::DiscoveryStatus() const
	{
		Interfaces::IEquipmentDiscoveryController::DiscoveryStatusSnapshot status;
		status.in_progress = m_SpiderEngine && (Navigation::SpiderEngine::State::Idle != m_SpiderEngine->GetState());
		status.last_cleared_count = m_LastRediscoveryClearedCount;
		return status;
	}

	bool OneTouchDevice::IsMenuReady() const
	{
		const bool uses_menu = IsEmulationActive() && (
			(OperatingStates::StartUp == m_OpState) ||
			(OperatingStates::Scraping == m_OpState) ||
			GoalInProgress() ||
			(KeyCommands::NoKeyCommand != m_KeyCommand_ToSend));

		if (!uses_menu || (nullptr == m_DataHub))
		{
			return true;
		}

		m_DataHub->NoteMenuInUse();
		return m_DataHub->IsAdapterQuiet();
	}

	bool OneTouchDevice::IsPanelClosedForService() const
	{
		if ((nullptr != m_DataHub) && (Kernel::EquipmentMode::Normal != m_DataHub->Mode()))
		{
			return true;
		}

		const auto page = m_MenuModel.DetectPage(DisplayedPage());
		return (Navigation::PageId::Service == page) || (Navigation::PageId::TimeOut == page);
	}

	void OneTouchDevice::ProcessControllerUpdates()
	{
		// Non-Status message variant - don't send key commands
		ProcessControllerUpdates(false);
	}

	void OneTouchDevice::ProcessControllerUpdates(bool is_status_message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ProcessControllerUpdates", std::source_location::current());

		LogTrace(Channel::Devices, [&] { return std::format("OneTouch ({}): ProcessControllerUpdates called: state={}, is_status={}, pending_cmd={}",
			DeviceId(), magic_enum::enum_name(m_OpState), is_status_message, magic_enum::enum_name(m_KeyCommand_ToSend)); });

		// NOTE: Do NOT reset m_KeyCommand_ToSend here. Commands can only be sent in
		// response to Status messages. If a command is set during a non-Status message
		// (e.g., MessageLong/Highlight), it must persist until the next Status message.

		// Non-emulated devices should not run the scraping state machine; they
		// passively observe screens driven by the physical device.  Skip straight
		// to NormalOperation on the first update.
		if (!IsEmulated() && (m_OpState == OperatingStates::ColdStart || m_OpState == OperatingStates::StartUp))
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): Non-emulated device detected - skipping scraping, entering NormalOperation", DeviceId()));
			m_OpState = OperatingStates::NormalOperation;
			Status(Devices::DeviceStatus_Normal{});
		}

		if (IsReplyHeld() || (Capabilities::ReplyLimit::None != CurrentReplyLimit()))
		{
			Signal_AckMessage(m_AckType_ToSend, KeyCommands::NoKeyCommand);
			return;
		}

		if (IsEmulated() && IsPanelClosedForService())
		{
			// Do not use the menus now. A start-up scrape and a read of the programs start again later.
			if ((OperatingStates::StartUp == m_OpState) || (OperatingStates::Scraping == m_OpState) || GoalInProgress())
			{
				const bool is_program_read = m_StartupProgramReadActive;
				DropPendingWork("the panel is in service mode or timeout mode");
				m_StartupProgramReadPending = m_StartupProgramReadPending || is_program_read;
			}
			m_KeyCommand_ToSend = KeyCommands::NoKeyCommand;
			Signal_AckMessage(m_AckType_ToSend, KeyCommands::NoKeyCommand);
			return;
		}

		if (!IsMenuReady())
		{
			// A late Serial Adapter query can still move the cursor: press nothing, and decide
			// nothing from a screen that can still change. A key that waits stays queued.
			Signal_AckMessage(m_AckType_ToSend, KeyCommands::NoKeyCommand);
			return;
		}

		switch (m_OpState)
		{
		case OperatingStates::ColdStart:
		{
			auto cold_start_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ProcessControllerUpdates -> cold_start", std::source_location::current());
			if (auto detected = m_MenuModel.DetectPage(DisplayedPage()); detected == Navigation::PageId::StartUp)
			{
				// Splash is still showing - stay in ColdStart and wait.
				// Page processor has already extracted model/type/revision.
				LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Cold start splash active - waiting for controller to transition", DeviceId()); });
			}
			else if (detected != Navigation::PageId::Unknown)
			{
				// Controller has moved past splash to a real page - start spider
				LogInfo(Channel::Devices, std::format("OneTouch ({}): Controller ready - proceeding to StartUp", DeviceId()));
				m_OpState = OperatingStates::StartUp;
				if (IsMenuReady()) { Scraping_ProcessStep_StartUp(); }
			}
			// else: Unknown page - stay in ColdStart, waiting for recognisable screen
			break;
		}

		case OperatingStates::StartUp:
		{
			auto start_up_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ProcessControllerUpdates -> start_up", std::source_location::current());
			LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Processing StartUp state", DeviceId()); });
			Scraping_ProcessStep_StartUp();
			break;
		}

		case OperatingStates::Scraping:
		{
			auto scraping_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ProcessControllerUpdates -> scraping", std::source_location::current());
			LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Processing Scraping state", DeviceId()); });
			Scraping_ProcessStep(is_status_message);
			break;
		}

		case OperatingStates::NormalOperation:
		{
			auto normal_operation_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ProcessControllerUpdates -> normal_operation", std::source_location::current());
			LogTrace(Channel::Devices, [&] { return std::format("OneTouch ({}): Processing NormalOperation state", DeviceId()); });
			// A goal acts on Status polls only. The controller polls again when the page is complete,
			// so at any other frame the screen can be half drawn. A key chosen there would also wait
			// for the next poll, where the goal's next step would replace it.
			if (is_status_message) { ServiceActiveGoal(); }
			SetpointRefresh_ProcessStep();
			if (is_status_message) { ReadProgramsAfterStartup(); }
			if (is_status_message) { CorrectPanelClock(); }
			if (is_status_message && m_DataHub) { m_EquipmentCheck.ProcessStep(*m_DataHub, DeviceId(), std::chrono::steady_clock::now()); }
			break;
		}

		case OperatingStates::ScrapingFaulted:
		{
			auto scraping_faulted_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ProcessControllerUpdates -> scraping_faulted", std::source_location::current());
			LogWarning(Channel::Scraping, std::format("OneTouch ({}): ScrapingFaulted state - device in unknown state, no commands will be sent", DeviceId()));
			// Do not send any commands - device state is unknown. But if the controller has
			// resumed coherent comms, this attempts to recover us back to NormalOperation.
			AttemptFaultRecovery(is_status_message);
			break;
		}

		case OperatingStates::FaultHasOccurred:
		{
			auto fault_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ProcessControllerUpdates -> fault", std::source_location::current());
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Processing FaultHasOccurred state", DeviceId()));
			// As for ScrapingFaulted: try to recover once the controller is talking coherently again.
			AttemptFaultRecovery(is_status_message);
			break;
		}
		}

		// Key commands can ONLY be sent in response to Status messages.
		// The controller ignores key commands in ACKs for other message types.
		if (is_status_message && (m_KeyCommand_ToSend != KeyCommands::NoKeyCommand) && !IsQueuedKeyStillValid())
		{
			LogWarning(Channel::Devices, std::format("OneTouch({}) : The screen changed before {} could be sent - not sending it", DeviceId(), magic_enum::enum_name(m_KeyCommand_ToSend)));
			m_KeyCommand_ToSend = KeyCommands::NoKeyCommand;
		}

		if (is_status_message && m_KeyCommand_ToSend != KeyCommands::NoKeyCommand)
		{
			LogTrace(Channel::Devices, [&] { return std::format("OneTouch({}) : Sending key command in Status ACK: {}", DeviceId(), magic_enum::enum_name(m_KeyCommand_ToSend)); });
			// Key commands must be sent with V1_Normal ACK type - the controller ignores
			// key commands in V2_Normal (0x80) ACKs.
			Signal_AckMessage(AckTypes::V1_Normal, m_KeyCommand_ToSend);
			// Clear the command after sending to prevent repeated sends
			m_KeyCommand_ToSend = KeyCommands::NoKeyCommand;
		}
		else
		{
			if (m_KeyCommand_ToSend != KeyCommands::NoKeyCommand)
			{
				LogDebug(Channel::Devices, [&] { return std::format("OneTouch({}) : Key command {} pending - will send on next Status message", DeviceId(), magic_enum::enum_name(m_KeyCommand_ToSend)); });
			}
			Signal_AckMessage(m_AckType_ToSend, KeyCommands::NoKeyCommand);
		}
	}

	void OneTouchDevice::WatchdogTimeoutOccurred()
	{
		using enum OperatingStates;

		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::WatchdogTimeoutOccurred", std::source_location::current());

		LogWarning(Channel::Devices, std::format("OneTouch({}) : Watchdog timeout occurred: state={}, timeout_duration={}s", DeviceId(), magic_enum::enum_name(m_OpState), ONETOUCH_TIMEOUT_DURATION.count()));

		CancelCommands("the panel stopped polling the controller");

		if (m_OpState == Scraping)
		{
			// Scraping was in progress when the watchdog fired.  Abandon the
			// scraping sequence and fall through to normal (passive) operation
			// so the device is at least partially functional.
			LogWarning(Channel::Devices, std::format("OneTouch({}) : Abandoning scraping due to watchdog timeout -> entering NormalOperation", DeviceId()));
			if (m_DataHub) { OneTouch::ValidateDiscoveredEquipment(*m_DataHub, DeviceId()); }
			// Startup discovery is over (degraded): allow periodic refresh, but do NOT seed the
			// timer - the timed-out crawl may never have reached Set AquaPure, so let the first
			// periodic re-scrape happen promptly to recover the configured setpoint.
			m_RefreshState.MarkStartupComplete();
			m_OpState = NormalOperation;
			m_ScrapingStallCounter = 0;
			Status(Devices::DeviceStatus_Normal{});
		}
		else if (m_OpState == StartUp || m_OpState == ColdStart)
		{
			// Never received a recognisable page during start-up.
			LogWarning(Channel::Devices, std::format("OneTouch({}) : No valid page received during startup -> entering FaultHasOccurred", DeviceId()));
			m_OpState = FaultHasOccurred;
			Status(Devices::DeviceStatus_FaultOccurred{});
		}
	}

	void OneTouchDevice::CancelCommands(std::string_view reason)
	{
		// A command must not take effect at some arbitrary later time when polling resumes.
		if (m_Navigator)
		{
			m_Runner.Cancel(*m_Navigator, DeviceId());
			m_Scraper->HoldProgramUpdates(false);
			m_StartupProgramReadActive = false;
			m_GoalCommandSent = false;
		}
		ReportAllCommandsAbandoned(std::string{ reason });
	}

	void OneTouchDevice::DropPendingWork(std::string_view reason)
	{
		CancelCommands(reason);
		m_KeyCommand_ToSend = KeyCommands::NoKeyCommand;

		if (m_RefreshInProgress)
		{
			// The menu is on a different page after the pause. The next visit starts from there.
			m_SpiderEngine->Cancel();
			m_Navigator->Reset();
			m_RefreshInProgress = false;
			m_RefreshState.NotifyScrapeFinished(std::chrono::steady_clock::now());
		}

		if ((OperatingStates::StartUp == m_OpState) || (OperatingStates::Scraping == m_OpState))
		{
			// The controller starts again at its first screen after the pause, so read the menus
			// again from the start.
			LogInfo(Channel::Devices, std::format("OneTouch ({}): Stopping the start-up scrape; it starts again later", DeviceId()));
			m_SpiderEngine->Cancel();
			m_Navigator->Reset();
			m_ScrapingStallCounter = 0;
			m_OpState = OperatingStates::ColdStart;
		}
	}

	void OneTouchDevice::AttemptFaultRecovery(bool is_status_message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::AttemptFaultRecovery", std::source_location::current());

		// Only a Status frame marks a fully-rendered, coherent page (the per-line MessageLong /
		// Highlight frames arrive mid-update). Counting only Status frames makes the hysteresis a
		// genuine "N coherent screen refreshes" confidence measure rather than per-byte noise.
		if (!is_status_message)
		{
			return;
		}

		// A RECOGNISED page is the evidence that the controller is talking coherently to our device
		// id again. An Unknown page (line noise, a partial/garbled screen, or a page this model does
		// not expose) breaks the streak, so recovery needs CONSECUTIVE good frames. This is the
		// backoff: a permanently-broken controller that never sustains a recognised page never
		// crosses the threshold and stays safely faulted (honestly reporting NotSupported) instead
		// of thrashing in and out of NormalOperation.
		const auto detected = m_MenuModel.DetectPage(DisplayedPage());
		if (Navigation::PageId::Unknown == detected)
		{
			if (0 != m_FaultRecoveryStatusCount)
			{
				LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): fault-recovery streak reset (no recognised page while {})", DeviceId(), magic_enum::enum_name(m_OpState)); });
			}
			m_FaultRecoveryStatusCount = 0;
			return;
		}

		if (++m_FaultRecoveryStatusCount < ONETOUCH_FAULT_RECOVERY_STATUS_FRAMES)
		{
			LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): controller responding while {} (page '{}', {}/{} good frames)",
				DeviceId(), magic_enum::enum_name(m_OpState), magic_enum::enum_name(detected), m_FaultRecoveryStatusCount, ONETOUCH_FAULT_RECOVERY_STATUS_FRAMES); });
			return;
		}

		// Threshold reached: the controller is coherent again. Degrade straight to NormalOperation,
		// mirroring the watchdog Scraping->NormalOperation recovery. We deliberately do NOT re-run
		// the full menu crawl: re-scraping would drive the keypad through the whole menu tree from a
		// controller whose responsiveness is still suspect, whereas NormalOperation restores actuation
		// immediately and re-acquires state passively + via the periodic setpoint refresh. Re-validate
		// the discovered equipment, allow the refresh to run, and reset the shared Navigator so the
		// first on-demand goal starts clean.
		LogWarning(Channel::Devices, std::format("OneTouch ({}): controller resumed comms (page '{}') - recovering from {} to NormalOperation",
			DeviceId(), magic_enum::enum_name(detected), magic_enum::enum_name(m_OpState)));

		if (m_DataHub) { OneTouch::ValidateDiscoveredEquipment(*m_DataHub, DeviceId()); }
		m_RefreshState.MarkStartupComplete();
		if (m_Navigator)
		{
			m_Navigator->Reset();
		}
		m_OpState = OperatingStates::NormalOperation;
		m_ScrapingStallCounter = 0;
		m_FaultRecoveryStatusCount = 0;
		Status(Devices::DeviceStatus_Normal{});
	}

	void OneTouchDevice::QueueKey(Navigation::NavKeyCommand nav_cmd)
	{
		m_KeyCommand_ToSend = ConvertNavKeyCommand(nav_cmd);
		m_KeyQueuedOn = CurrentKeyContext();
	}

	OneTouchDevice::KeyContext OneTouchDevice::CurrentKeyContext() const
	{
		return { m_MenuModel.DetectPage(DisplayedPage()), m_HighlightedLine, OneTouch::LineText(DisplayedPage(), m_HighlightedLine) };
	}

	bool OneTouchDevice::IsQueuedKeyStillValid() const
	{
		// A key chosen between two polls waits for the next one. If the controller restarts or closes
		// the page in that time, the same key acts on another page. Select acts on the row under the
		// cursor, so that row must be the same too.
		const auto now = CurrentKeyContext();
		if (now.page != m_KeyQueuedOn.page)
		{
			return false;
		}
		return (KeyCommands::Select != m_KeyCommand_ToSend) || (now == m_KeyQueuedOn);
	}

	OneTouchDevice::KeyCommands OneTouchDevice::ConvertNavKeyCommand(Navigation::NavKeyCommand nav_cmd)
	{
		switch (nav_cmd)
		{
		case Navigation::NavKeyCommand::NoCommand:
			return KeyCommands::NoKeyCommand;
		case Navigation::NavKeyCommand::PageDown_Or_Select1:
			return KeyCommands::PageDown_Or_Select1;
		case Navigation::NavKeyCommand::Back:
			return KeyCommands::Back_Or_Select2;
		case Navigation::NavKeyCommand::PageUp_Or_Select3:
			return KeyCommands::PageUp_Or_Select3;
		case Navigation::NavKeyCommand::Select:
			return KeyCommands::Select;
		case Navigation::NavKeyCommand::LineDown:
			return KeyCommands::LineDown;
		case Navigation::NavKeyCommand::LineUp:
			return KeyCommands::LineUp;
		default:
			return KeyCommands::NoKeyCommand;
		}
	}

	Capabilities::ActuationResult OneTouchDevice::ActuateDevice(const std::shared_ptr<Kernel::AuxillaryDevice>& device, Capabilities::ActuationAction action)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ActuateDevice", std::source_location::current());

		if (nullptr == device)
		{
			return Capabilities::ActuationResult::MappingFailed;
		}

		// Passive/suppressed (cannot transmit) or in a dead-end fault state (a queued goal would
		// be stranded): refuse honestly so the dispatcher can fall back. Transient startup states
		// are NOT blocked - the goal is serviced once scraping completes.
		if (auto reason = ReasonCannotActuate("actuate equipment"); reason.has_value())
		{
			return reason.value();
		}

		auto label = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{});
		if (!label.has_value() || Utility::TrimWhitespace(label.value()).empty())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Cannot actuate a device with no label", DeviceId()));
			return Capabilities::ActuationResult::MappingFailed;
		}
		const std::string target_label{ Utility::TrimWhitespace(label.value()) };

		// The keypad Select is a pure in-place TOGGLE. For an explicit On/Off, only act
		// when the device's current state differs; if it already matches the request,
		// succeed as a no-op rather than toggling it the wrong way.
		if (action != Capabilities::ActuationAction::Toggle)
		{
			const bool want_on{ action == Capabilities::ActuationAction::On };
			if (auto current = CurrentOnState(device); current.has_value() && (current.value() == want_on))
			{
				LogInfo(Channel::Devices, std::format("OneTouch ({}): '{}' already {} - no actuation required", DeviceId(), target_label, want_on ? "ON" : "OFF"));
				return Capabilities::ActuationResult::Accepted;
			}
		}

		if ((nullptr != m_DataHub) && Kernel::IsSharedAuxillaryName(m_DataHub->Devices, target_label))
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): More than one auxiliary has the name '{}', and the pages show only the name - not switching", DeviceId(), target_label));
			return Capabilities::ActuationResult::MappingFailed;
		}

		// One goal at a time: reject a new request while any toggle/setpoint goal is
		// mid-navigation so two cursor walks never interleave on the single shared Navigator.
		InterruptBackgroundReading();
		if (GoalInProgress())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Busy actuating; rejecting request for '{}'", DeviceId(), target_label));
			return Capabilities::ActuationResult::Busy;
		}

		const auto want_on = (action == Capabilities::ActuationAction::Toggle)
			? std::nullopt
			: std::optional<bool>{ action == Capabilities::ActuationAction::On };

		m_Runner.TryStart(std::make_unique<OneTouch::ToggleGoal>(target_label, want_on));
		LogInfo(Channel::Devices, std::format("OneTouch ({}): Queued {} of '{}'", DeviceId(), magic_enum::enum_name(action), target_label));
		return Capabilities::ActuationResult::Accepted;
	}

	std::optional<bool> OneTouchDevice::CurrentOnState(const std::shared_ptr<Kernel::AuxillaryDevice>& device) const
	{
		namespace ATT = Kernel::AuxillaryTraitsTypes;

		if (!device->AuxillaryTraits.Has(ATT::AuxillaryTypeTrait{}))
		{
			return std::nullopt;
		}

		if (*(device->AuxillaryTraits[ATT::AuxillaryTypeTrait{}]) == ATT::AuxillaryTypes::Pump)
		{
			if (auto s = device->AuxillaryTraits.TryGet(ATT::PumpStatusTrait{}); s.has_value())
			{
				return (s.value() == Kernel::PumpStatuses::Running);
			}
			return std::nullopt;
		}

		if (auto s = device->AuxillaryTraits.TryGet(ATT::AuxillaryStatusTrait{}); s.has_value())
		{
			return (s.value() == Kernel::AuxillaryStatuses::On);
		}

		// A heater ends here on purpose. Its recorded state changes only when the panel happens to
		// show the right page, so ToggleGoal reads the row itself before it presses anything.
		return std::nullopt;
	}

	void OneTouchDevice::ServiceActiveGoal()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ServiceActiveGoal", std::source_location::current());

		if (!m_Navigator || !m_Runner.HasActiveGoal())
		{
			return;
		}

		// A per-cycle view of the single shared keypad: the current screen, the cursor line and the
		// shared Navigator. The goal drives it and emits at most one key, which we translate into the
		// wire KeyCommands (actually sent on the next Status message by ProcessControllerUpdates).
		OneTouch::KeypadContext ctx{ DeviceId(), DisplayedPage(), m_HighlightedLine, *m_Navigator };
		const auto finished = m_Runner.Service(ctx);
		if (finished.has_value())
		{
			m_StartupProgramReadActive = false;
			m_Scraper->HoldProgramUpdates(false);
		}
		if (ctx.command_sent || ((OneTouch::GoalStatus::Done == finished) && !m_GoalCommandSent))
		{
			ReportCommandSent();
		}
		m_GoalCommandSent = !finished.has_value() && (m_GoalCommandSent || ctx.command_sent);

		if (OneTouch::GoalStatus::Done == finished)
		{
			if (ctx.result_shown)
			{
				ReportCommandConfirmed();
			}
		}
		else if (OneTouch::GoalStatus::Failed == finished)
		{
			ReportCommandAbandoned("the controller could not complete the menu steps");
		}

		if (ctx.emitted_key.has_value())
		{
			QueueKey(ctx.emitted_key.value());
		}
	}

	void OneTouchDevice::InterruptBackgroundReading()
	{
		if (m_RefreshInProgress)
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): A command interrupts the setpoint refresh; the app reads the setpoint after it", DeviceId()));
			m_SpiderEngine->Cancel();
			m_Navigator->Reset();
			m_KeyCommand_ToSend = KeyCommands::NoKeyCommand;
			m_RefreshInProgress = false;
			m_RefreshState.LatchStaleRequest();
		}

		if (m_StartupProgramReadActive && m_Runner.HasActiveGoal())
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): A command interrupts the read of the controller programs; the app reads them after it", DeviceId()));
			m_Runner.Cancel(*m_Navigator, DeviceId());
			m_Scraper->HoldProgramUpdates(false);
			m_KeyCommand_ToSend = KeyCommands::NoKeyCommand;
			m_StartupProgramReadActive = false;
			m_StartupProgramReadPending = true;
		}
	}

	bool OneTouchDevice::GoalInProgress() const
	{
		return m_Runner.HasActiveGoal()
			|| m_RefreshInProgress;
	}

	std::optional<Capabilities::ActuationResult> OneTouchDevice::ReasonCannotActuate(std::string_view what) const
	{
		// A passive OneTouch never transmits key commands (non-emulated or presence-suppressed),
		// so it cannot actuate; gate on IsEmulationActive() rather than IsEmulated().
		if (!IsEmulationActive())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Not actively emulating - cannot {}", DeviceId(), what));
			return Capabilities::ActuationResult::NotSupported;
		}

		// Key commands only ride the ACK to a master Status poll. When the master is not polling this
		// address a goal would never be serviced, so refuse it and let the dispatcher fall back.
		if (!IsRunning())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): master is not polling this address - cannot {}", DeviceId(), what));
			return Capabilities::ActuationResult::NotSupported;
		}

		// Dead-end fault states (ScrapingFaulted / FaultHasOccurred) never run the per-frame
		// service step that drains a queued goal (NormalOperation only), so a goal queued here
		// would be stranded while the caller is told it succeeded. Refuse honestly with
		// NotSupported so the dispatcher can fall back. Transient startup states are NOT blocked.
		if (OperatingStates::ScrapingFaulted == m_OpState || OperatingStates::FaultHasOccurred == m_OpState)
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): controller is in fault state {} - cannot {}", DeviceId(), magic_enum::enum_name(m_OpState), what));
			return Capabilities::ActuationResult::NotSupported;
		}

		return std::nullopt;
	}

	void OneTouchDevice::EnableChlorinatorSetpointRefresh(std::chrono::seconds interval)
	{
		m_RefreshState.Configure(interval);
		LogInfo(Channel::Devices, std::format("OneTouch ({}): Chlorinator setpoint refresh {} (interval {}s)",
			DeviceId(), m_RefreshState.IsEnabled() ? "enabled" : "disabled", interval.count()));
	}

	void OneTouchDevice::LeaveMenuPage()
	{
		// An open page accepts keys until the controller closes it, about a minute later. On a page
		// with values, a stray key in that time can change one.
		const auto detected = m_MenuModel.DetectPage(DisplayedPage());
		const auto* page = m_MenuModel.GetPage(detected);
		if (page && (detected != Navigation::PageId::System) && page->SupportsKey(Navigation::EdgeTrigger::Back))
		{
			QueueKey(Navigation::NavKeyCommand::Back);
		}
	}

	void OneTouchDevice::SetpointRefresh_ProcessStep()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::SetpointRefresh_ProcessStep", std::source_location::current());

		if (!m_SpiderEngine || !m_Navigator)
		{
			return;
		}

		// Drive an in-flight read-only refresh crawl (visit Set AquaPure so its page processor
		// re-scrapes the configured %, then leave that page).
		if (m_RefreshInProgress)
		{
			if (++m_RefreshStepCount > ONETOUCH_SETPOINT_REFRESH_STEP_LIMIT)
			{
				LogDebug(Channel::Scraping, [&] { return std::format("OneTouch ({}): setpoint refresh exceeded step limit - abandoning", DeviceId()); });
				m_Navigator->Reset();
				m_RefreshInProgress = false;
				m_RefreshState.NotifyScrapeFinished(std::chrono::steady_clock::now());
				LeaveMenuPage();
				return;
			}

			const auto nav_cmd = m_SpiderEngine->ProcessStep(DisplayedPage(), m_HighlightedLine);
			if (const auto state = m_SpiderEngine->GetState(); state == Navigation::SpiderEngine::State::Complete || state == Navigation::SpiderEngine::State::Failed)
			{
				LogDebug(Channel::Scraping, [&] { return std::format("OneTouch ({}): setpoint refresh crawl {} ({} pages visited)",
					DeviceId(),
					(state == Navigation::SpiderEngine::State::Complete) ? "complete" : "failed",
					m_SpiderEngine->GetVisitedPages().size()); });
				m_RefreshState.SetPageAbsent(m_SpiderEngine->GetFailedPages().contains(Navigation::PageId::SetAquapure));
				m_Navigator->Reset();
				m_RefreshInProgress = false;
				m_RefreshState.NotifyScrapeFinished(std::chrono::steady_clock::now());
				LeaveMenuPage();
				return;
			}

			if (nav_cmd.has_value())
			{
				QueueKey(nav_cmd.value());
			}
			return;
		}

		// A stale-setpoint request from the wire side (the panel is commanding something the
		// configured target does not explain). Only the instance that can actually act on it
		// consumes it: a passive OneTouch (the physical 0x40) must not swallow the request meant
		// for the emulated 0x41. The latch is then subject to the same gates as any other trigger.
		if (IsEmulationActive() && m_DataHub && m_DataHub->ConsumeChlorinatorSetpointRefreshRequest())
		{
			m_RefreshState.LatchStaleRequest();
		}

		// Not in progress: decide whether to start a refresh this tick. The decision struct
		// applies all the gating (enabled / configured / actively emulating / menu free / startup
		// finished / interval-or-recovery), so a passive or busy device never navigates.
		if (m_RefreshState.Evaluate(IsEmulationActive(), GoalInProgress(), (m_DataHub && OneTouch::DataHubChlorinatorOnline(*m_DataHub)), std::chrono::steady_clock::now()) != ChlorinatorSetpointRefresh::Action::Scrape)
		{
			return;
		}

		// The crawl can only start from a page of the menu model. A command can end on another page (a
		// controller program, for example), and the panel leaves that page by itself. Until then, a
		// crawl would only keep the keypad busy.
		if (Navigation::PageId::Unknown == m_MenuModel.DetectPage(DisplayedPage()))
		{
			return;
		}

		LogInfo(Channel::Scraping, std::format("OneTouch ({}): starting read-only Set AquaPure setpoint refresh", DeviceId()));

		auto policy = std::make_unique<Navigation::TargetedVisitPolicy>(
			std::set<Navigation::PageId>{ Navigation::PageId::SetAquapure });
		m_SpiderEngine->StartCrawl(std::move(policy));
		m_RefreshInProgress = true;
		m_RefreshStepCount = 0;
		m_RefreshState.NotifyScrapeStarted(std::chrono::steady_clock::now());

		if (!IsMenuReady())
		{
			return;
		}

		// Drive the first step immediately (mirrors Scraping_ProcessStep_StartUp).
		const auto nav_cmd = m_SpiderEngine->ProcessStep(DisplayedPage(), m_HighlightedLine);
		if (nav_cmd.has_value())
		{
			QueueKey(nav_cmd.value());
		}
	}

	Capabilities::ActuationResult OneTouchDevice::SetPoolSetpoint(uint8_t temperature)
	{
		const bool has_one_body = m_DataHub && (Kernel::PoolConfigurations::SingleBody == m_DataHub->PoolConfiguration);
		return QueueValueEdit(Navigation::PageId::SetTemperature, SETTEMP_POOL_HEAT_LINE, has_one_body ? "Temp1" : "Pool Heat", temperature, "pool setpoint");
	}

	bool OneTouchDevice::CanChangePanelSetPoint(Kernel::PanelSetPoint) const
	{
		return m_DataHub
			&& Jandy::Startup::IsFeatureOn(m_DataHub->PanelFeatures.set_point_editing, Jandy::Startup::PanelFeature::SetPointEditing, m_DataHub->EquipmentVersions.FirmwareRevision(), m_DataHub->HasRealIAqualink)
			&& !m_DataHub->IsReplay
			&& IsEmulationActive();
	}

	Capabilities::ActuationResult OneTouchDevice::ChangePanelSetPoint(Kernel::PanelSetPoint set_point, uint8_t degrees)
	{
		if (!CanChangePanelSetPoint(set_point))
		{
			return Capabilities::ActuationResult::NotSupported;
		}
		if (Kernel::PanelSetPoint::SecondPool == set_point)
		{
			return QueueValueEdit(Navigation::PageId::SetTemperature, SETTEMP_SECOND_LINE, "Temp2", degrees, "second pool setpoint");
		}
		if (const auto reason = ReasonCannotActuate("change the freeze protection"); reason.has_value())
		{
			return reason.value();
		}

		InterruptBackgroundReading();
		if (GoalInProgress())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Busy; cannot change the freeze protection", DeviceId()));
			return Capabilities::ActuationResult::Busy;
		}

		m_Runner.TryStart(std::make_unique<OneTouch::FreezeProtectionGoal>(m_DataHub, degrees));
		LogInfo(Channel::Devices, std::format("OneTouch ({}): Queued freeze protection set point {}", DeviceId(), degrees));
		return Capabilities::ActuationResult::Accepted;
	}

	Capabilities::ActuationResult OneTouchDevice::SetSpaSetpoint(uint8_t temperature)
	{
		return QueueValueEdit(Navigation::PageId::SetTemperature, SETTEMP_SPA_HEAT_LINE, "Spa Heat", temperature, "spa setpoint");
	}

	Capabilities::ActuationResult OneTouchDevice::SetChlorinatorPercentage(uint8_t percentage, Kernel::BodyOfWaterIds body)
	{
		// Pool and spa are INDEPENDENT setpoints and the Set AquaPure page carries a row for each
		// (line 3 = Pool, line 4 = Spa; verified vs onetouch_chlorinator.cap), so edit the row the
		// caller asked for. Writing the pool row for a spa request would silently change the wrong
		// body, which the reader would then report back as if nothing had happened.
		if ((body != Kernel::BodyOfWaterIds::Pool) && (body != Kernel::BodyOfWaterIds::Spa))
		{
			return Capabilities::ActuationResult::InvalidValue;
		}

		// The OneTouch edits AquaPure % in 5% steps, so the target must be a multiple of 5
		// for the value-step loop to land exactly. Round to the nearest 5 and clamp to 100.
		const uint8_t clamped = (percentage > 100) ? 100 : percentage;
		const auto rounded = static_cast<uint8_t>(((clamped + (ONETOUCH_CHLORINATOR_STEP / 2)) / ONETOUCH_CHLORINATOR_STEP) * ONETOUCH_CHLORINATOR_STEP);

		const bool is_spa = (Kernel::BodyOfWaterIds::Spa == body);
		const uint8_t line = is_spa ? OneTouchScraper::SETAQUAPURE_SPA_LINE : OneTouchScraper::SETAQUAPURE_POOL_LINE;
		const char* const row_label = is_spa ? "Set Spa" : "Set Pool";

		return QueueValueEdit(Navigation::PageId::SetAquapure, line, row_label, rounded, "chlorinator %", rounded == percentage);
	}

	Capabilities::ActuationResult OneTouchDevice::QueueValueEdit(Navigation::PageId page, uint8_t line, std::string label, int target, std::string desc, bool is_exact)
	{
		// Passive/suppressed or in a dead-end fault state: refuse honestly (a queued edit would
		// be stranded) so the dispatcher can fall back.
		if (auto reason = ReasonCannotActuate(std::format("edit {}", desc)); reason.has_value())
		{
			return reason.value();
		}

		// One goal at a time: reject while any goal is mid-navigation so two cursor walks
		// never interleave on the single shared Navigator.
		InterruptBackgroundReading();
		if (GoalInProgress())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Busy actuating; rejecting {} request", DeviceId(), desc));
			return Capabilities::ActuationResult::Busy;
		}

		LogInfo(Channel::Devices, std::format("OneTouch ({}): Queued {} -> {}", DeviceId(), desc, target));
		m_Runner.TryStart(std::make_unique<OneTouch::ValueEditGoal>(page, line, std::move(label), target, std::move(desc), is_exact));
		return Capabilities::ActuationResult::Accepted;
	}

	Capabilities::ActuationResult OneTouchDevice::SetChlorinatorBoost(bool enable)
	{
		if (auto reason = ReasonCannotActuate(std::format("{} boost", enable ? "start" : "stop")); reason.has_value())
		{
			return reason.value();
		}

		InterruptBackgroundReading();
		if (GoalInProgress())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Busy actuating; rejecting boost {} request", DeviceId(), enable ? "start" : "stop"));
			return Capabilities::ActuationResult::Busy;
		}

		m_Runner.TryStart(std::make_unique<OneTouch::BoostGoal>(enable));
		LogInfo(Channel::Devices, std::format("OneTouch ({}): Queued chlorinator boost {}", DeviceId(), enable ? "start" : "stop"));
		return Capabilities::ActuationResult::Accepted;
	}



	Capabilities::ActuationResult OneTouchDevice::SetSpaSwitchAssignment(uint8_t switch_number, uint8_t button_number, const std::string& function)
	{
		// Passive/suppressed (cannot transmit) or in a dead-end fault state: refuse honestly. The
		// screen-driven spa-switch service step runs ONLY in NormalOperation, so a goal queued while
		// faulted would be stranded until comms recover - the same gate the other capability methods
		// apply (this path previously checked only emulation, letting a faulted panel accept it).
		if (auto reason = ReasonCannotActuate("program spa-switch assignment"); reason.has_value())
		{
			return reason.value();
		}

		if ((switch_number < 1) || (button_number < 1) || function.empty())
		{
			return Capabilities::ActuationResult::InvalidValue;
		}

		// One goal at a time on the single shared keypad.
		InterruptBackgroundReading();
		if (GoalInProgress())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Busy actuating; rejecting spa-switch assignment {}:{}", DeviceId(), switch_number, button_number));
			return Capabilities::ActuationResult::Busy;
		}

		LogInfo(Channel::Devices, std::format("OneTouch ({}): Queued spa-switch {}:{} -> '{}'", DeviceId(), switch_number, button_number, function));
		m_Runner.TryStart(std::make_unique<OneTouch::SpaSwitchGoal>(switch_number, button_number, function));
		return Capabilities::ActuationResult::Accepted;
	}

	std::vector<std::string> OneTouchDevice::AvailableFunctions() const
	{
		// The OneTouch picker cycles the shared canonical list (docs/alwin32/spaside-remotes.md).
		return Utility::KnownSpaSwitchFunctions();
	}


	bool OneTouchDevice::CanSetLaminarPattern() const
	{
		return m_DataHub
			&& Jandy::Startup::IsFeatureOn(m_DataHub->PanelFeatures.laminar_pattern, Jandy::Startup::PanelFeature::LaminarPattern, m_DataHub->EquipmentVersions.FirmwareRevision(), m_DataHub->HasRealIAqualink)
			&& !m_DataHub->IsReplay
			&& IsEmulationActive();
	}

	Capabilities::ActuationResult OneTouchDevice::SetLaminarPattern(Kernel::LightPatterns pattern)
	{
		if (!CanSetLaminarPattern())
		{
			return Capabilities::ActuationResult::NotSupported;
		}
		if (const auto reason = ReasonCannotActuate("set the laminar pattern"); reason.has_value())
		{
			return reason.value();
		}

		InterruptBackgroundReading();
		if (GoalInProgress())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Busy; cannot set the laminar pattern", DeviceId()));
			return Capabilities::ActuationResult::Busy;
		}

		m_Runner.TryStart(std::make_unique<OneTouch::LaminarPatternGoal>(pattern));
		LogInfo(Channel::Devices, std::format("OneTouch ({}): Queued laminar pattern {}", DeviceId(), magic_enum::enum_name(pattern)));
		return Capabilities::ActuationResult::Accepted;
	}

	bool OneTouchDevice::CanChangeChemistryController() const
	{
		return m_DataHub
			&& m_DataHub->ChemistryController().has_value()
			&& Jandy::Startup::IsFeatureOn(m_DataHub->PanelFeatures.chemlink_editing, Jandy::Startup::PanelFeature::ChemlinkEditing, m_DataHub->EquipmentVersions.FirmwareRevision(), m_DataHub->HasRealIAqualink)
			&& !m_DataHub->IsReplay
			&& IsEmulationActive();
	}

	Capabilities::ActuationResult OneTouchDevice::ChangeChemistryController(const Kernel::ChemistryControllerChange& change)
	{
		if (!CanChangeChemistryController())
		{
			return Capabilities::ActuationResult::NotSupported;
		}
		if (const auto reason = ReasonCannotActuate("change the ChemLink"); reason.has_value())
		{
			return reason.value();
		}

		InterruptBackgroundReading();
		if (GoalInProgress())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Busy; cannot change the ChemLink", DeviceId()));
			return Capabilities::ActuationResult::Busy;
		}

		m_Runner.TryStart(std::make_unique<OneTouch::ChemlinkGoal>(change));
		LogInfo(Channel::Devices, std::format("OneTouch ({}): Queued ChemLink change: {}", DeviceId(), Kernel::Describe(change)));
		return Capabilities::ActuationResult::Accepted;
	}

	bool OneTouchDevice::CanEditSpaLink() const
	{
		return m_DataHub
			&& Jandy::Startup::IsFeatureOn(m_DataHub->PanelFeatures.spa_link_editing, Jandy::Startup::PanelFeature::SpaLinkEditing, m_DataHub->EquipmentVersions.FirmwareRevision(), m_DataHub->HasRealIAqualink)
			&& !m_DataHub->IsReplay
			&& IsEmulationActive();
	}

	Capabilities::ActuationResult OneTouchDevice::ReadSpaLink()
	{
		return StartSpaLinkGoal({});
	}

	Capabilities::ActuationResult OneTouchDevice::SetSpaLinkButtons(const std::map<uint8_t, std::string>& buttons)
	{
		if (!CanEditSpaLink())
		{
			return Capabilities::ActuationResult::NotSupported;
		}

		// The names come from the panel, so the app must read them first.
		const auto& functions = m_DataHub->SpaLink.Functions;
		const bool is_valid = !buttons.empty() && std::ranges::all_of(buttons, [&functions](const auto& entry)
		{
			return (entry.first >= 1) && (entry.first <= Kernel::SpaLink::BUTTON_COUNT) && std::ranges::contains(functions, entry.second);
		});
		return is_valid ? StartSpaLinkGoal(buttons) : Capabilities::ActuationResult::InvalidValue;
	}

	Capabilities::ActuationResult OneTouchDevice::StartSpaLinkGoal(const std::map<uint8_t, std::string>& changes)
	{
		if (!CanEditSpaLink())
		{
			return Capabilities::ActuationResult::NotSupported;
		}
		if (const auto reason = ReasonCannotActuate("open the Spa Link menu"); reason.has_value())
		{
			return reason.value();
		}

		InterruptBackgroundReading();
		if (GoalInProgress())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Busy; cannot open the Spa Link menu", DeviceId()));
			return Capabilities::ActuationResult::Busy;
		}

		auto goal = std::make_unique<OneTouch::SpaLinkGoal>(m_DataHub, changes);
		LogInfo(Channel::Devices, std::format("OneTouch ({}): Queued: {}", DeviceId(), goal->Description()));
		m_Runner.TryStart(std::move(goal));
		return Capabilities::ActuationResult::Accepted;
	}

	//=========================================================================
	// Controller-schedule WRITE (ControllerScheduleWriter). Drives the emulated
	// keypad through the Program menu to create / edit / delete one of the
	// controller's own internal Program timers. RE'd from
	// captures/onetouch_program.cap; see docs/onetouch_schedule_protocol.md.
	//=========================================================================

	Capabilities::ActuationResult OneTouchDevice::QueueScheduleWrite(OneTouch::ScheduleWriteOp op, const Scheduling::ControllerSchedule& existing, const Scheduling::ControllerSchedule& program, std::string desc)
	{
		// Passive/suppressed or in a dead-end fault state: refuse honestly (a queued goal would be
		// stranded) so the dispatcher can fall back to another writer.
		if (auto reason = ReasonCannotActuate(desc); reason.has_value())
		{
			return reason.value();
		}

		// The panel lists the equipment by name only. If two entries have this name, the app cannot
		// tell which one the request is for.
		if (m_Scraper->IsDuplicateProgramTarget(program.target))
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): cannot {} -- the panel lists more than one '{}'", DeviceId(), desc, program.target));
			return Capabilities::ActuationResult::NotSupported;
		}

		// One goal at a time on the single shared keypad.
		InterruptBackgroundReading();
		if (GoalInProgress())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Busy actuating; rejecting {}", DeviceId(), desc));
			return Capabilities::ActuationResult::Busy;
		}

		LogInfo(Channel::Devices, std::format("OneTouch ({}): Queued {}", DeviceId(), desc));
		m_Runner.TryStart(std::make_unique<OneTouch::ScheduleWriteGoal>(op, existing, program, std::move(desc)));
		return Capabilities::ActuationResult::Accepted;
	}

	Capabilities::ActuationResult OneTouchDevice::CreateControllerProgram(const Scheduling::ControllerSchedule& program)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::CreateControllerProgram", std::source_location::current());

		// The controller can only represent a constrained subset (single equipment on/off span on an
		// all/weekdays/weekends/single-day selection) - reject anything it can't BEFORE the panel walk.
		if (!IsEmulationActive())
		{
			LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): CreateControllerProgram rejected -- device is passive", DeviceId()); });
			return Capabilities::ActuationResult::NotSupported;
		}
		if (const auto feasibility = Scheduling::CheckControllerCandidate(program); !feasibility.promotable)
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): CreateControllerProgram rejected -- not controller-representable (target='{}')", DeviceId(), program.target));
			return Capabilities::ActuationResult::InvalidValue;
		}

		return QueueScheduleWrite(OneTouch::ScheduleWriteOp::Create, program, program, std::format("create controller program '{}'", program.target));
	}

	Capabilities::ActuationResult OneTouchDevice::DeleteControllerProgram(const Scheduling::ControllerSchedule& program)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::DeleteControllerProgram", std::source_location::current());

		if (!IsEmulationActive())
		{
			LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): DeleteControllerProgram rejected -- device is passive", DeviceId()); });
			return Capabilities::ActuationResult::NotSupported;
		}
		if (program.target.empty())
		{
			return Capabilities::ActuationResult::InvalidValue;
		}

		return QueueScheduleWrite(OneTouch::ScheduleWriteOp::Delete, program, program, std::format("delete controller program '{}'", program.target));
	}

	Capabilities::ActuationResult OneTouchDevice::EditControllerProgram(const Scheduling::ControllerSchedule& existing, const Scheduling::ControllerSchedule& desired)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::EditControllerProgram", std::source_location::current());

		if (!IsEmulationActive())
		{
			LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): EditControllerProgram rejected -- device is passive", DeviceId()); });
			return Capabilities::ActuationResult::NotSupported;
		}
		if (existing.target.empty())
		{
			return Capabilities::ActuationResult::InvalidValue;
		}
		// The desired program must be one the controller can represent -- same gate as create.
		if (const auto feasibility = Scheduling::CheckControllerCandidate(desired); !feasibility.promotable)
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): EditControllerProgram rejected -- desired not controller-representable (target='{}')", DeviceId(), desired.target));
			return Capabilities::ActuationResult::InvalidValue;
		}

		// The panel's Change Program editor has no equipment field, so an edit cannot move a program.
		if (!Utility::EqualsCaseInsensitive(existing.target, desired.target))
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): EditControllerProgram rejected -- cannot move a program from '{}' to '{}'", DeviceId(), existing.target, desired.target));
			return Capabilities::ActuationResult::InvalidValue;
		}

		return QueueScheduleWrite(OneTouch::ScheduleWriteOp::Edit, existing, desired, std::format("edit controller program '{}'", existing.target));
	}


	Capabilities::ActuationResult OneTouchDevice::ReadControllerPrograms()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ReadControllerPrograms", std::source_location::current());

		if (auto reason = ReasonCannotActuate("read controller programs"); reason.has_value())
		{
			return reason.value();
		}
		if (GoalInProgress())
		{
			LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Busy actuating; rejecting a read of the controller programs", DeviceId()); });
			return Capabilities::ActuationResult::Busy;
		}

		LogInfo(Channel::Devices, std::format("OneTouch ({}): Queued a read of the controller programs", DeviceId()));
		m_Scraper->HoldProgramUpdates(true);
		m_Runner.TryStart(std::make_unique<OneTouch::ProgramReadGoal>([this](const OneTouch::ProgramList& list) { m_Scraper->PublishProgramList(list); }));
		return Capabilities::ActuationResult::Accepted;
	}

	bool OneTouchDevice::IsReadingControllerPrograms() const
	{
		// The scraper holds its single-page updates from the start of a read to its end.
		return m_Scraper->IsHoldingProgramUpdates();
	}

	void OneTouchDevice::ReadProgramsAfterStartup()
	{
		if (!m_StartupProgramReadPending || GoalInProgress())
		{
			return;
		}
		m_StartupProgramReadPending = false;

		// Another panel (an AqualinkTouch, which is faster) may already have read them.
		if (!m_Scraper->HasFullProgramList())
		{
			m_StartupProgramReadActive = (Capabilities::ActuationResult::Accepted == ReadControllerPrograms());
		}
	}

	void OneTouchDevice::Scraping_ProcessStep_StartUp()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::Scraping_ProcessStep_StartUp", std::source_location::current());

		LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Processing StartUp scraping step", DeviceId()); });

		Status(Devices::DeviceStatus_Initializing{});

		// Start the SpiderEngine crawl if not already active
		if (m_SpiderEngine->GetState() == Navigation::SpiderEngine::State::Idle)
		{
			// If a real iAqualink2 has already seeded aux labels onto the DataHub,
			// skip the slow "Label Aux" crawl (~36 pages under a 30s watchdog) and
			// reuse those labels. Otherwise fall back to the full scrape so non-IAQ
			// systems still discover their aux labels.
			const bool skip_label_pages = (m_DataHub && OneTouch::DataHubHasSeededAuxLabels(*m_DataHub));
			if (skip_label_pages)
			{
				LogInfo(Channel::Scraping, std::format("OneTouch ({}): IAQ-seeded aux labels present on DataHub - skipping Label Aux scrape", DeviceId()));
			}
			else
			{
				LogDebug(Channel::Scraping, [&] { return std::format("OneTouch ({}): No seeded aux labels found - performing full Label Aux scrape", DeviceId()); });
			}

			// Use FullDiscoveryVisitPolicy for startup - visits all navigable pages
			auto policy = std::make_unique<Navigation::FullDiscoveryVisitPolicy>(
				[this](Navigation::PageId page, [[maybe_unused]] const Utility::ScreenDataPage& content)
				{
					LogDebug(Channel::Scraping, [&] { return std::format("OneTouch ({}): SpiderEngine visited page {}",
						DeviceId(), std::to_underlying(page)); });
				},
				[this]()
				{
					LogInfo(Channel::Scraping, std::format("OneTouch ({}): SpiderEngine startup crawl complete", DeviceId()));
				},
				skip_label_pages,
				[this](const Navigation::MenuEdge& edge) { return !m_DataHub || OneTouch::PanelCanHaveAuxRow(*m_DataHub, edge); }
			);
			m_SpiderEngine->StartCrawl(std::move(policy));
		}

		// Transition to Scraping state - the SpiderEngine handles sync internally
		m_OpState = OperatingStates::Scraping;
		m_ScrapingStallCounter = 0;

		// Process the first step immediately
		Scraping_ProcessStep();
	}

	void OneTouchDevice::CorrectPanelClock()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::CorrectPanelClock", std::source_location::current());

		constexpr std::chrono::seconds CHECK_INTERVAL{ 10 };

		const auto steady_now = std::chrono::steady_clock::now();
		if (!m_DataHub || m_DataHub->IsReplay || !IsEmulationActive() || GoalInProgress() || (steady_now < m_NextClockCheck))
		{
			return;
		}
		m_NextClockCheck = steady_now + CHECK_INTERVAL;

		if (!Jandy::Startup::IsFeatureOn(m_DataHub->PanelFeatures.clock_correction, Jandy::Startup::PanelFeature::ClockCorrection, m_DataHub->EquipmentVersions.FirmwareRevision(), m_DataHub->HasRealIAqualink))
		{
			return;
		}

		// The goal can only start from a page of the menu model.
		if (Navigation::PageId::Unknown == m_MenuModel.DetectPage(DisplayedPage()))
		{
			return;
		}

		const auto now = std::chrono::system_clock::now();
		const auto decision = m_ClockCorrection.Evaluate({
			.now = now,
			.reading = m_DataHub->PanelClock,
			.clock_synchronised = Platform::IsSystemClockSynchronised(),
			.time_zone_known = PanelClockCorrection::IsLocalTimeZoneKnown(now),
			.programs = m_ScheduleStore.get()
		});

		if (decision != std::exchange(m_LastClockDecision, decision))
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): Panel clock: {}", DeviceId(), PanelClockCorrection::Describe(decision)));
		}
		if (PanelClockCorrection::Decision::SetClock != decision)
		{
			return;
		}

		LogWarning(Channel::Devices, std::format("OneTouch ({}): The clock of the panel is {} minutes wrong - setting it to the local time", DeviceId(), m_DataHub->PanelClock->Difference().count()));
		m_ClockCorrection.NoteAttempt(now);

		// The panel starts the new minute when it gets the time, so round to the nearest minute.
		StartClockGoal([]() { return Kernel::ToLocalMinute(std::chrono::system_clock::now() + std::chrono::seconds{ 30 }); });
	}

	void OneTouchDevice::StartClockGoal(std::function<std::optional<OneTouch::SetClockGoal::LocalMinute>()> time_now)
	{
		m_Runner.TryStart(std::make_unique<OneTouch::SetClockGoal>(std::move(time_now)));
	}

	bool OneTouchDevice::ServiceGoalDuringScrape(bool is_status_message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::ServiceGoalDuringScrape", std::source_location::current());

		if (!m_Runner.HasActiveGoal())
		{
			m_SpiderEngine->Resume();
			return false;
		}

		if (Navigation::SpiderEngine::State::Paused != m_SpiderEngine->GetState())
		{
			LogInfo(Channel::Scraping, std::format("OneTouch ({}): A command interrupts the start-up scrape", DeviceId()));
			m_SpiderEngine->Pause();
			m_KeyCommand_ToSend = KeyCommands::NoKeyCommand;
		}

		// As in NormalOperation, a goal acts on Status polls only.
		if (is_status_message)
		{
			ServiceActiveGoal();
		}
		m_ScrapingStallCounter = 0;
		return true;
	}

	void OneTouchDevice::Scraping_ProcessStep(bool is_status_message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::Scraping_ProcessStep", std::source_location::current());

		if (!m_SpiderEngine || !m_Navigator)
		{
			LogWarning(Channel::Scraping, std::format("OneTouch ({}): No active spider engine or navigator", DeviceId()));
			m_OpState = OperatingStates::NormalOperation;
			Status(Devices::DeviceStatus_Normal{});
			return;
		}

		if (ServiceGoalDuringScrape(is_status_message))
		{
			return;
		}

		// Delegate to SpiderEngine
		auto nav_cmd = m_SpiderEngine->ProcessStep(DisplayedPage(), m_HighlightedLine);

		// Check engine state
		if (m_SpiderEngine->GetState() == Navigation::SpiderEngine::State::Complete)
		{
			LogInfo(Channel::Scraping, std::format("OneTouch ({}): Startup scrape complete ({} pages visited) - entering NormalOperation",
				DeviceId(), m_SpiderEngine->GetVisitedPages().size()));
			if (m_SpiderEngine) { m_MenuSurveyResult = OneTouch::BuildMenuSurvey(*m_SpiderEngine, m_MenuModel, DeviceId()); }
			m_EquipmentCheck.Start(std::chrono::steady_clock::now());
			if (m_DataHub) { m_EquipmentCheck.ProcessStep(*m_DataHub, DeviceId(), std::chrono::steady_clock::now()); }

			// The startup crawl already visited Set AquaPure (its page processor scraped the
			// configured %), so mark startup complete and seed the refresh timer from now - the
			// first periodic re-scrape is then a full interval away rather than immediate. If the
			// crawl could not reach Set AquaPure, the panel cannot see a chlorinator, so hold the refresh
			// until one is online.
			m_RefreshState.SetPageAbsent(m_SpiderEngine->GetFailedPages().contains(Navigation::PageId::SetAquapure));
			m_RefreshState.MarkStartupComplete();
			m_RefreshState.NotifyScrapeFinished(std::chrono::steady_clock::now());

			m_StartupProgramReadPending = true;

			m_Navigator->Reset();
			m_OpState = OperatingStates::NormalOperation;
			Status(Devices::DeviceStatus_Normal{});
			return;
		}

		if (m_SpiderEngine->GetState() == Navigation::SpiderEngine::State::Failed)
		{
			LogError(Channel::Scraping, std::format("OneTouch ({}): SpiderEngine failed - entering ScrapingFaulted", DeviceId()));
			m_StartupProgramReadPending = true;   // after the recovery
			m_OpState = OperatingStates::ScrapingFaulted;
			Status(Devices::DeviceStatus_FaultOccurred{});
			return;
		}

		// If we got a command, convert and queue it
		if (nav_cmd.has_value())
		{
			QueueKey(nav_cmd.value());
			m_ScrapingStallCounter = 0;
			LogDebug(Channel::Scraping, [&] { return std::format("OneTouch ({}): Sending navigation command: {}",
				DeviceId(), magic_enum::enum_name(m_KeyCommand_ToSend)); });
		}
		else
		{
			// No command - check if we're on a transient page (no edges = controller auto-transitions)
			auto detected = m_MenuModel.DetectPage(DisplayedPage());
			const auto* page_info = (detected != Navigation::PageId::Unknown)
				? m_MenuModel.GetPage(detected) : nullptr;

			if (page_info && page_info->edges.empty())
			{
				// On a transient page - don't count as stall, controller will auto-transition
				LogDebug(Channel::Scraping, [&] { return std::format("OneTouch ({}): On transient page '{}' - waiting for controller to transition",
					DeviceId(), page_info->name); });
				m_ScrapingStallCounter = 0;
			}
			else if (m_Navigator && (m_Navigator->GetState() == Navigation::Navigator::State::WaitingForPage
				|| m_Navigator->GetState() == Navigation::Navigator::State::MovingCursor))
			{
				// Navigator is actively waiting for a Status message to decrement the
				// pending counter — non-Status messages (MessageLong, Highlight, etc.)
				// trigger ProcessStep but that's not a stall.
				m_ScrapingStallCounter = 0;
			}
			else
			{
				m_ScrapingStallCounter++;

				if (m_ScrapingStallCounter >= ONETOUCH_SCRAPING_STALL_LIMIT)
				{
					LogWarning(Channel::Scraping, std::format("OneTouch ({}): Scraping stalled for {} iterations",
						DeviceId(), m_ScrapingStallCounter));
					// Reset stall counter and let the spider engine handle recovery
					m_ScrapingStallCounter = 0;
				}
			}
		}
	}

	nlohmann::json OneTouchDevice::DescribeDiagnostics() const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchDevice::DescribeDiagnostics", std::source_location::current());

		nlohmann::json j;

		j["device_type"] = "OneTouch";
		j["device_id"] = std::format("0x{:02x}", DeviceId().Id()());
		j["operating_state"] = std::string(magic_enum::enum_name(m_OpState));

		j["screen"] = DescribeScreen();

		// Navigator state
		if (m_Navigator)
		{
			nlohmann::json nav;
			nav["state"] = std::string(magic_enum::enum_name(m_Navigator->GetState()));
			nav["current_page"] = std::string(magic_enum::enum_name(m_Navigator->GetCurrentPage()));
			nav["target_page"] = std::string(magic_enum::enum_name(m_Navigator->GetTargetPage()));
			nav["cursor_line"] = m_Navigator->GetCursorLine();
			nav["synced"] = m_Navigator->IsSynced();
			j["navigator"] = nav;
		}

		// Spider engine state
		if (m_SpiderEngine)
		{
			nlohmann::json spider;
			spider["state"] = std::string(magic_enum::enum_name(m_SpiderEngine->GetState()));
			spider["visited_count"] = static_cast<uint32_t>(m_SpiderEngine->GetVisitedPages().size());
			spider["current_target"] = std::string(magic_enum::enum_name(m_SpiderEngine->GetCurrentTarget()));
			spider["label_scrape_skipped"] = (m_DataHub && OneTouch::DataHubHasSeededAuxLabels(*m_DataHub));
			j["spider_engine"] = spider;
		}

		// Menu survey health (populated once the startup crawl completes): which pages were
		// reached and which could not be, split into expected-absent (capability-gated, e.g.
		// the iAqualink / chlorinator pages) vs notable failures every panel should have.
		if (m_MenuSurveyResult.has_value())
		{
			const auto& survey = m_MenuSurveyResult.value();
			nlohmann::json menu_survey;
			menu_survey["pages_reached"] = survey.PagesReached;
			menu_survey["equipment_page_reached"] = survey.EquipmentPageReached;
			menu_survey["expected_absent"] = survey.ExpectedAbsent;
			menu_survey["notable_failures"] = survey.NotableFailures;
			j["menu_survey"] = std::move(menu_survey);
		}

		j["scraping_stall_counter"] = m_ScrapingStallCounter;
		j["highlighted_line"] = m_HighlightedLine;
		j["pending_key_command"] = std::string(magic_enum::enum_name(m_KeyCommand_ToSend));
		j["ack_type"] = std::string(magic_enum::enum_name(m_AckType_ToSend));
		j["is_emulated"] = IsEmulated();
		j["emulation_suppressed"] = IsEmulationSuppressed();
		j["recent_commands"] = DescribeRecentCommands();
		j["is_running"] = IsRunning();

		return j;
	}

}
// namespace AqualinkAutomate::Devices
