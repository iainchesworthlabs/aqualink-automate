#include <bit>
#include <cctype>
#include <format>
#include <functional>
#include <source_location>

#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include "logging/logging.h"
#include "devices/device_status.h"
#include "devices/iaq_device.h"
#include "formatters/jandy_device_formatters.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/device_graph/device_names.h"
#include "messages/iaq/iaq_message_control_data_response.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "scheduling/promotion_constraints.h"
#include "utility/spa_switch_assignment.h"
#include "utility/string_manipulation.h"
#include "startup/jandy_panel_features.h"

using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Profiling;

namespace AqualinkAutomate::Devices
{

	namespace
	{
		// IAQ (AqualinkTouch 0x33) UI navigation / chlorinator command bytes.  These ride
		// the 0x33 ACK channel as documented in iaq_protocol.md; named here so the queue
		// builders below are self-describing rather than a string of bare hex literals.
		constexpr uint8_t IAQ_CMD_BACK{ 0x02 };                 // navigate back / clean state
		constexpr uint8_t IAQ_CMD_PAGE_BUTTON_BASE{ 0x11 };     // press on-screen PageButton index N -> 0x11 + N
		constexpr uint8_t IAQ_CMD_SUBMIT_VALUE{ 0x80 };         // submit the entered value

		// Set Temperature page (verified vs iaq_aux_setpoint.cap): from a clean state, 0x14
		// opens the Set Temperature page; on it Pool Heat is button index 0 (0x11) and Spa
		// Heat is button index 2 (0x13); the absolute value is submitted as control-data.
		constexpr uint8_t IAQ_CMD_OPEN_SETTEMP_PAGE{ 0x14 };    // open the Set Temperature page (button index 3)
		constexpr uint8_t IAQ_CMD_SELECT_POOL_HEAT{ 0x11 };     // Set Temp page: Pool Heat (button index 0)
		constexpr uint8_t IAQ_CMD_SELECT_SPA_HEAT{ 0x13 };      // Set Temp page: Spa Heat (button index 2)

		constexpr char IAQ_BUTTON_INDEX_POOL{ '1' };            // ASCII value-field prefix for control-data values ("1" + value)

		// (The spa-switch and controller-schedule navigation constants + DayCommandFor /
		// ScheduleTimeValue helpers moved with their write state machines to
		// iaq_spaswitch_writer.cpp and iaq_schedule_writer.cpp respectively.)
	}
	// namespace

	IAQDevice::IAQDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator, bool is_emulated) :
		JandyController(device_id, hub_locator),
		Capabilities::Restartable(IAQ_TIMEOUT_DURATION),
		Capabilities::Screen(IAQ_STATUS_PAGE_LINES),
		Capabilities::Emulated(is_emulated),
		m_SM_PageUpdate(m_StatusPage),
		m_SM_TableUpdate(m_TableInfo),
		m_ProfilingDomain(Factory::ProfilingUnitFactory::Instance().CreateDomain("IAQDevice"))
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::IAQDevice", std::source_location::current());

		LogInfo(Channel::Devices, std::format("Creating IAQDevice: device_id={}, emulated={}, timeout={}s", *device_id, is_emulated, IAQ_TIMEOUT_DURATION.count()));

		m_ProfilingDomain->Start();

		// Read-only sink for the controller's internal schedules parsed off the
		// Schedule list page. Absent on a passive/test rig that registers no store.
		m_ControllerScheduleStore = hub_locator.TryFind<Scheduling::ControllerScheduleStore>();

		m_SM_PageUpdate.initiate();
		m_SM_TableUpdate.initiate();

		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_AuxStatus>(std::bind_front(&IAQDevice::Slot_IAQ_AuxStatus, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_CommandReady>(std::bind_front(&IAQDevice::Slot_IAQ_CommandReady, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_ControlReady>(std::bind_front(&IAQDevice::Slot_IAQ_ControlReady, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_Heartbeat>(std::bind_front(&IAQDevice::Slot_IAQ_Heartbeat, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_MainStatus>(std::bind_front(&IAQDevice::Slot_IAQ_MainStatus, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_MessageLong>(std::bind_front(&IAQDevice::Slot_IAQ_MessageLong, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_OneTouchStatus>(std::bind_front(&IAQDevice::Slot_IAQ_OneTouchStatus, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_PageButton>(std::bind_front(&IAQDevice::Slot_IAQ_PageButton, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_PageContinue>(std::bind_front(&IAQDevice::Slot_IAQ_PageContinue, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_PageEnd>(std::bind_front(&IAQDevice::Slot_IAQ_PageEnd, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_PageMessage>(std::bind_front(&IAQDevice::Slot_IAQ_PageMessage, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_PageStart>(std::bind_front(&IAQDevice::Slot_IAQ_PageStart, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_Poll>(std::bind_front(&IAQDevice::Slot_IAQ_Poll, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::JandyMessage_Probe>(std::bind_front(&IAQDevice::Slot_IAQ_Probe, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_StartUp>(std::bind_front(&IAQDevice::Slot_IAQ_StartUp, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_TableMessage>(std::bind_front(&IAQDevice::Slot_IAQ_TableMessage, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_TitleMessage>(std::bind_front(&IAQDevice::Slot_IAQ_TitleMessage, this), DeviceId().Id());

		LogInfo(Channel::Devices, std::format("IAQ ({}): IAQDevice construction complete - device ready", DeviceId()));
	}

	IAQDevice::~IAQDevice()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::~IAQDevice", std::source_location::current());

		// The end-of-life log formats a string (std::format can throw) and the
		// profiling domain teardown reaches into a backend; a destructor must not let
		// either escape (cpp:S1048), so both are guarded.
		try
		{
			LogInfo(Channel::Devices, std::format("IAQ ({}): Destroying IAQDevice: final state was {}", DeviceId(), magic_enum::enum_name(m_OpState)));

			m_ProfilingDomain->End();
		}
		catch (...)   // NOSONAR(cpp:S1181) — destructor boundary: nothing may escape a dtor (S1048)
		{
			// Swallow — nothing may escape a destructor.
		}
	}

	void IAQDevice::QueueCommand(uint8_t command)
	{
		LogDebug(Channel::Devices, [this, command]() { return std::format("IAQ ({}): Queuing command: 0x{:02x}", DeviceId(), command); });
		m_PendingCommand = command;
	}

	void IAQDevice::SelectPageButton(uint8_t button_index)
	{
		// On the AqualinkTouch (0x33) page protocol a button is "pressed" by sending the
		// command (0x11 + button_index) in the next IAQ_Poll ACK: 0x11 selects the page's
		// button index 0 (AqualinkD calls these KEY_IAQTCH_KEY01..KEY15), so on-screen button
		// N is 0x11 + N. The
		// command is page-relative -- it presses whatever button currently occupies that
		// index -- which is how the master drives navigation between pages.
		const auto command = static_cast<uint8_t>(IAQ_CMD_PAGE_BUTTON_BASE + button_index);
		LogInfo(Channel::Devices, [this, button_index, command]() { return std::format("IAQ ({}): SelectPageButton(index={}) -> queuing page command 0x{:02x}", DeviceId(), button_index, command); });
		QueueCommand(command);
	}

	void IAQDevice::EnablePageSurvey(const IAQ::PageRegistry& registry)
	{
		m_PageSurvey.Enable(registry);
		LogInfo(Channel::Devices, [this, &registry]() { return std::format("IAQ ({}): Page survey armed with {} target page(s)", DeviceId(), registry.size()); });
	}

	void IAQDevice::MaybeStartPageSurvey()
	{
		// Source data the pushed home page doesn't carry by visiting a small declarative set of
		// pages -- targeted navigation, not a menu crawl. Only an emulated panel drives the bus,
		// it runs once, and only after the home page is established (so navigation is well-defined).
		if (!IsEmulated() || !m_PageSurvey.IsArmed())
		{
			return;
		}

		auto commands = m_PageSurvey.Consume();
		LogInfo(Channel::Devices, [this, &commands]() { return std::format("IAQ ({}): Home established -> starting page survey ({} command(s) over {} target page(s))",
			DeviceId(), commands.size(), m_PageSurvey.TargetCount()); });
		m_CommandQueue.assign(commands.begin(), commands.end());

		// The schedule list hangs off the menu, not the home page, so the button-path survey cannot
		// reach it; the page-gated schedule walk does, once the survey has drained.
		m_StartupScheduleReadPending = true;
	}

	Capabilities::ActuationResult IAQDevice::SetChlorinatorPercentage(uint8_t percentage, Kernel::BodyOfWaterIds body)
	{
		// Delegate to the page-gated AquaPure write state machine. It walks Menu -> AquaPure page
		// VERIFYING each hop, resolves the requested body's row BY LABEL on that page, and submits
		// the ABSOLUTE value -- the fast path, versus the OneTouch writer's 5%-per-keypress
		// stepping. The command channel's busy state (a draining sequence or an in-flight
		// control-data handshake) gates a fresh goal, mirroring the writer's one-goal-at-a-time rule.
		return m_AquaPureWriter.QueuePercentage(percentage, body, CanTransmit(), ChannelBusy(), DeviceId());
	}

	Capabilities::ActuationResult IAQDevice::SetChlorinatorBoost(bool enable)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::SetChlorinatorBoost", std::source_location::current());

		// Quick Boost is a toggle and the AquaPure page does not say whether boost is running, so
		// take the state from the chlorinator's own frames.
		if (CanTransmit())
		{
			std::optional<Kernel::ChlorinatorBoostModes> mode;
			if (const auto chlorinators = (nullptr != m_DataHub) ? m_DataHub->Chlorinators() : std::vector<std::shared_ptr<Kernel::AuxillaryDevice>>{}; !chlorinators.empty())
			{
				mode = chlorinators.front()->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::BoostModeTrait{});
			}

			if (mode.has_value() && ((Kernel::ChlorinatorBoostModes::Boost == mode.value()) == enable))
			{
				LogInfo(Channel::Devices, [this, enable]() { return std::format("IAQ ({}): Chlorinator boost is already {} - nothing to do", DeviceId(), enable ? "on" : "off"); });
				return Capabilities::ActuationResult::Accepted;
			}

			if (!mode.has_value() && !enable)
			{
				// Pressing could START boost. The OneTouch reads its own boost page, so let it try.
				LogWarning(Channel::Devices, [this]() { return std::format("IAQ ({}): Cannot tell whether boost is running - not pressing Quick Boost to stop it", DeviceId()); });
				return Capabilities::ActuationResult::NotSupported;
			}
		}

		return m_AquaPureWriter.QueueBoost(enable, CanTransmit(), ChannelBusy(), DeviceId());
	}

	bool IAQDevice::ChannelBusy() const
	{
		// ONE poll-ACK command channel serves every writer, so a goal in any of them blocks the
		// rest -- otherwise two page-gated walks would interleave their key presses and could
		// commit a value on whichever screen happened to be showing. IsBusy() covers the legacy
		// command queue and an open control-data handshake; m_PendingCommand is a button press
		// still waiting for its poll.
		return m_AquaPureWriter.HasPendingGoal()
			|| m_SetPointWriter.HasPendingGoal()
			|| m_SpaSwitchWriter.HasPendingGoal()
			|| m_ScheduleWriter.HasPendingGoal()
			|| (0x00 != m_PendingCommand)
			|| IsBusy();
	}

	bool IAQDevice::CanTransmit() const
	{
		// A panel that has only found this address, or that restarts, does not collect commands.
		return IsEmulationActive() && IsRunning() && m_IsPolled;
	}

	Capabilities::ActuationResult IAQDevice::ActuatePageButton(uint8_t button_index)
	{
		if (!CanTransmit())
		{
			LogWarning(Channel::Devices, [this]() { return std::format("IAQ ({}): Not actively emulating or not being polled - cannot press a page button", DeviceId()); });
			return Capabilities::ActuationResult::NotSupported;
		}

		if (ChannelBusy())
		{
			LogWarning(Channel::Devices, [this, button_index]() { return std::format("IAQ ({}): Busy - rejecting press of page button {}", DeviceId(), button_index); });
			return Capabilities::ActuationResult::Busy;
		}

		SelectPageButton(button_index);
		return Capabilities::ActuationResult::Accepted;
	}

	Capabilities::ActuationResult IAQDevice::ActuateDevice(const std::shared_ptr<Kernel::AuxillaryDevice>& device, Capabilities::ActuationAction action)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::ActuateDevice", std::source_location::current());

		if (nullptr == device)
		{
			return Capabilities::ActuationResult::MappingFailed;
		}

		// A passive IAQ never transmits, so it cannot actuate. This is true both for a
		// non-emulated instance AND for an emulated one that has been presence-suppressed
		// (a real device answered at its address), so gate on IsEmulationActive() rather
		// than IsEmulated(). Nor can one the master is not polling: commands ride the poll ACK.
		// Report NotSupported so the dispatcher can fall back.
		if (!CanTransmit())
		{
			LogWarning(Channel::Devices, [this]() { return std::format("IAQ ({}): Not actively emulating or not being polled - cannot actuate equipment", DeviceId()); });
			return Capabilities::ActuationResult::NotSupported;
		}

		auto label = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{});
		if (!label.has_value() || Utility::TrimWhitespace(label.value()).empty())
		{
			LogWarning(Channel::Devices, [this]() { return std::format("IAQ ({}): Cannot actuate a device with no label", DeviceId()); });
			return Capabilities::ActuationResult::MappingFailed;
		}
		const std::string target_label{ Utility::TrimWhitespace(label.value()) };

		if ((nullptr != m_DataHub) && Kernel::IsSharedAuxillaryName(m_DataHub->Devices, target_label))
		{
			LogWarning(Channel::Devices, std::format("IAQ ({}): More than one auxiliary has the name '{}', and the pages show only the name - not switching", DeviceId(), target_label));
			return Capabilities::ActuationResult::MappingFailed;
		}

		// Mid-sequence the panel may be showing any page, so neither the button lookup below nor a
		// press would be reliable -- and a press would overwrite the sequence's next command.
		if (ChannelBusy())
		{
			LogWarning(Channel::Devices, [this, &target_label]() { return std::format("IAQ ({}): Busy - rejecting request for '{}'", DeviceId(), target_label); });
			return Capabilities::ActuationResult::Busy;
		}

		// LIMITATION (capture-gated follow-up): the IAQ can only actuate a device whose
		// button is on the CURRENTLY-rendered page. If the target isn't visible we report
		// MappingFailed; the CommandDispatcher then falls back to another controller (e.g.
		// an emulated OneTouch, which crawls menus). In an IAQ-only rig the command fails
		// honestly. A full fix -- navigate to the page that hosts the button before
		// pressing -- needs the page-navigation command sequence reverse-engineered from a
		// live capture, so it is deliberately out of scope here.
		auto button_index = m_PageModel.FindButtonByLabel(target_label);
		if (!button_index.has_value())
		{
			LogWarning(Channel::Devices, [this, &target_label]() { return std::format("IAQ ({}): No on-screen button matches '{}' (current page not showing it)", DeviceId(), target_label); });
			return Capabilities::ActuationResult::MappingFailed;
		}

		// Pressing the button is a pure TOGGLE. For an explicit On/Off, only press when the
		// button's current on-screen status differs from the request; otherwise succeed as a
		// no-op rather than toggling it the wrong way.
		if (action != Capabilities::ActuationAction::On && action != Capabilities::ActuationAction::Off)
		{
			// Toggle: always press.
		}
		else
		{
			const bool want_on{ action == Capabilities::ActuationAction::On };
			const auto status = m_PageModel.Buttons().at(button_index.value()).status;
			const bool is_on = (status == Messages::ButtonStatuses::On) || (status == Messages::ButtonStatuses::Enabled) || (status == Messages::ButtonStatuses::EnabledStandby);
			if (status != Messages::ButtonStatuses::Unknown && is_on == want_on)
			{
				LogInfo(Channel::Devices, [this, &target_label, want_on]() { return std::format("IAQ ({}): '{}' already {} - no actuation required", DeviceId(), target_label, want_on ? "ON" : "OFF"); });
				return Capabilities::ActuationResult::Accepted;
			}
		}

		LogInfo(Channel::Devices, [this, &target_label, &button_index]() { return std::format("IAQ ({}): Toggling '{}' via page button index {}", DeviceId(), target_label, button_index.value()); });
		SelectPageButton(button_index.value());
		return Capabilities::ActuationResult::Accepted;
	}

	Capabilities::ActuationResult IAQDevice::QueueSetpoint(uint8_t select_field_command, uint8_t temperature, const char* body_name)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::QueueSetpoint", std::source_location::current());

		if (!CanTransmit())
		{
			LogWarning(Channel::Devices, [this, body_name]() { return std::format("IAQ ({}): Not actively emulating or not being polled - cannot set {} setpoint", DeviceId(), body_name); });
			return Capabilities::ActuationResult::NotSupported;
		}

		if (ChannelBusy())
		{
			LogWarning(Channel::Devices, [this, body_name]() { return std::format("IAQ ({}): Busy - rejecting {} setpoint request", DeviceId(), body_name); });
			return Capabilities::ActuationResult::Busy;
		}

		LogInfo(Channel::Devices, [this, body_name, temperature]() { return std::format("IAQ ({}): Set {} setpoint -> {} - queuing value-submit sequence", DeviceId(), body_name, static_cast<int>(temperature)); });

		// Verified vs iaq_aux_setpoint.cap: BACK -> open Set Temp page -> select the field
		// button -> submit; the absolute value rides the control-data response as "1" + value
		// (e.g. pool 31 -> "131", spa 39 -> "139") - the field is chosen by the button, not the prefix.
		m_CommandQueue.clear();
		m_CommandQueue.push_back(IAQ_CMD_BACK);
		m_CommandQueue.push_back(IAQ_CMD_OPEN_SETTEMP_PAGE);
		m_CommandQueue.push_back(select_field_command);
		m_CommandQueue.push_back(IAQ_CMD_SUBMIT_VALUE);

		ArmControlValue(std::format("{}{}", IAQ_BUTTON_INDEX_POOL, temperature));

		return Capabilities::ActuationResult::Accepted;
	}

	Capabilities::ActuationResult IAQDevice::SetPoolSetpoint(uint8_t temperature)
	{
		return QueueSetpoint(IAQ_CMD_SELECT_POOL_HEAT, temperature, "pool");
	}

	Capabilities::ActuationResult IAQDevice::SetSpaSetpoint(uint8_t temperature)
	{
		if ((nullptr != m_DataHub) && (Kernel::PoolConfigurations::SingleBody == m_DataHub->PoolConfiguration))
		{
			return Capabilities::ActuationResult::MappingFailed;   // this button is the second set point there
		}
		return QueueSetpoint(IAQ_CMD_SELECT_SPA_HEAT, temperature, "spa");
	}

	bool IAQDevice::CanChangePanelSetPoint(Kernel::PanelSetPoint) const
	{
		return m_DataHub
			&& Jandy::Startup::IsFeatureOn(m_DataHub->PanelFeatures.set_point_editing, Jandy::Startup::PanelFeature::SetPointEditing, m_DataHub->EquipmentVersions.FirmwareRevision(), m_DataHub->HasRealIAqualink)
			&& !m_DataHub->IsReplay
			&& CanTransmit();
	}

	Capabilities::ActuationResult IAQDevice::ChangePanelSetPoint(Kernel::PanelSetPoint set_point, uint8_t degrees)
	{
		return m_SetPointWriter.Queue(set_point, degrees, CanChangePanelSetPoint(set_point), ChannelBusy(), DeviceId());
	}

	Capabilities::ActuationResult IAQDevice::SetSpaSwitchAssignment(uint8_t switch_number, uint8_t button_number, const std::string& function)
	{
		// Delegate to the extracted spa-switch write state machine. The command channel's busy state
		// (a draining sequence or an in-flight control-data handshake) gates a fresh goal, mirroring
		// the writer's own one-goal-at-a-time rule.
		return m_SpaSwitchWriter.Queue(switch_number, button_number, function, CanTransmit(), ChannelBusy(), DeviceId());
	}

	std::vector<std::string> IAQDevice::AvailableFunctions() const
	{
		// The iAQ's live picker (group 0x01) is only present transiently mid-edit; absent a
		// persisted decode, surface the shared canonical list (docs/alwin32/spaside-remotes.md).
		return Utility::KnownSpaSwitchFunctions();
	}

	Capabilities::ActuationResult IAQDevice::CreateControllerProgram(const Scheduling::ControllerSchedule& program)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::CreateControllerProgram", std::source_location::current());

		// Delegate to the extracted controller-schedule write state machine. Busy = another writer or
		// the command channel is occupied; the writer applies its own passive / feasibility gates.
		return m_ScheduleWriter.QueueCreate(program, CanTransmit() && m_ScheduleWriter.CanChangePrograms(), ChannelBusy(), DeviceId());
	}

	Capabilities::ActuationResult IAQDevice::DeleteControllerProgram(const Scheduling::ControllerSchedule& program)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::DeleteControllerProgram", std::source_location::current());

		return m_ScheduleWriter.QueueDelete(program, CanTransmit() && m_ScheduleWriter.CanChangePrograms(), ChannelBusy(), DeviceId());
	}

	Capabilities::ActuationResult IAQDevice::EditControllerProgram(const Scheduling::ControllerSchedule& existing, const Scheduling::ControllerSchedule& desired)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::EditControllerProgram", std::source_location::current());

		return m_ScheduleWriter.QueueEdit(existing, desired, CanTransmit() && m_ScheduleWriter.CanChangePrograms(), ChannelBusy(), DeviceId());
	}

	Capabilities::ActuationResult IAQDevice::ReadControllerPrograms()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::ReadControllerPrograms", std::source_location::current());

		return m_ScheduleWriter.QueueRead(CanTransmit(), ChannelBusy(), DeviceId());
	}

	void IAQDevice::ProcessControllerUpdates()
	{
		ProcessControllerUpdates(false);
	}

	void IAQDevice::ProcessControllerUpdates(bool is_poll_message, uint8_t acknowledged)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::ProcessControllerUpdates", std::source_location::current());

		LogTrace(Channel::Devices, [this, is_poll_message]() { return std::format("IAQ ({}): ProcessControllerUpdates called: state={}, is_poll={}, pending_cmd=0x{:02x}",
			DeviceId(), magic_enum::enum_name(m_OpState), is_poll_message, m_PendingCommand); });

		// This id has been addressed on the bus (poll/status), so any later watchdog
		// timeout is a genuine drop-out rather than "never present".
		m_HasReceivedData = true;

		// Non-emulated devices skip straight to NormalOperation on the first update.
		if (!IsEmulated() && IsAwaitingValidData())
		{
			LogInfo(Channel::Devices, [this]() { return std::format("IAQ ({}): Non-emulated device detected - entering NormalOperation", DeviceId()); });
			m_OpState = OperatingStates::NormalOperation;
			Status(Devices::DeviceStatus_Normal{});
		}

		if (IsReplyHeld())
		{
			return;   // a command waits for the next poll
		}

		switch (m_OpState)
		{
		case OperatingStates::StartUp:
		{
			LogDebug(Channel::Devices, [this]() { return std::format("IAQ ({}): Processing StartUp state - waiting for MainStatus/AuxStatus", DeviceId()); });
			Status(Devices::DeviceStatus_Initializing{});
			break;
		}

		case OperatingStates::NormalOperation:
		{
			LogTrace(Channel::Devices, [this]() { return std::format("IAQ ({}): Processing NormalOperation state", DeviceId()); });
			break;
		}

		case OperatingStates::FaultHasOccurred:
		{
			LogWarning(Channel::Devices, [this]() { return std::format("IAQ ({}): Processing FaultHasOccurred state", DeviceId()); });
			break;
		}

		case OperatingStates::NotPresent:
		{
			// Device not present yet; nothing to process for this update.
			break;
		}
		}

		// Service an in-flight spa-switch write goal: it inspects the current page + decoded picker
		// rows and sets m_PendingCommand to the single next command (or leaves it 0 to dwell). Poll
		// only -- commands ride the poll ACK. The command queue is empty while such a goal is active
		// (enforced at queue time), so the send block below carries m_PendingCommand on the wire.
		if (is_poll_message && m_SpaSwitchWriter.HasPendingGoal())
		{
			m_SpaSwitchWriter.ProcessStep(m_PageModel, *this, m_DataHub.get(), DeviceId());
		}

		// Learn the menu -> AquaPure route whenever the menu page happens to render, for ANY reason
		// (the spa-switch writer walks through it, for instance), so a later chlorinator request can
		// answer honestly up-front instead of discovering the route mid-navigation. Cheap, and a
		// no-op off that page.
		m_AquaPureWriter.ObserveMenuPage(m_PageModel);

		// Service an in-flight chlorinator (AquaPure) write goal: it inspects the current page and
		// sets the single next command, verifying each navigation hop before the following one.
		// Poll only -- commands ride the poll ACK - and mutually exclusive with the other writers.
		if (is_poll_message && m_AquaPureWriter.HasPendingGoal())
		{
			m_AquaPureWriter.ProcessStep(m_PageModel, *this, DeviceId());
		}

		if (is_poll_message && m_SetPointWriter.HasPendingGoal())
		{
			m_SetPointWriter.ProcessStep(m_PageModel, m_StatusPage[0].Text, *this, DeviceId());
		}

		// Read the controller's programs once at start-up, as soon as the page survey is finished.
		// The first poll after a gap cannot carry a command yet, so the read waits for the next one.
		if (is_poll_message && m_StartupScheduleReadPending && CanTransmit() && !ChannelBusy())
		{
			m_StartupScheduleReadPending = false;
			ReadControllerPrograms();
		}

		// Service an in-flight controller-schedule write goal (create a program) the same way:
		// it inspects the current page + decoded picker rows and sets m_PendingCommand to the next
		// command. Poll only, and mutually exclusive with the spa-switch goal / command queue.
		if (is_poll_message && m_ScheduleWriter.HasPendingGoal())
		{
			m_ScheduleWriter.ProcessStep(m_PageModel, m_StatusPage, *this, DeviceId());
		}

		if (is_poll_message)
		{
			ExpireControlReadyWait();
		}

		// Commands can only be sent in response to IAQ_Poll messages.
		if (is_poll_message && !m_CommandQueue.empty())
		{
			auto cmd = m_CommandQueue.front();
			m_CommandQueue.pop_front();
			LogDebug(Channel::Devices, [this, cmd]() { return std::format("IAQ ({}): Sending queued command in Poll ACK: 0x{:02x} ({} remaining)",
				DeviceId(), cmd, m_CommandQueue.size()); });
			Signal_AckMessage(static_cast<uint8_t>(0x00), cmd);
			m_IsNumberDue = m_AwaitingControlReady && (IAQ_CMD_SUBMIT_VALUE == cmd);
		}
		else if (is_poll_message && m_PendingCommand != 0x00)
		{
			LogDebug(Channel::Devices, [this]() { return std::format("IAQ ({}): Sending command in Poll ACK: 0x{:02x}", DeviceId(), m_PendingCommand); });
			Signal_AckMessage(static_cast<uint8_t>(0x00), m_PendingCommand);
			m_IsNumberDue = m_AwaitingControlReady && (IAQ_CMD_SUBMIT_VALUE == m_PendingCommand);
			m_PendingCommand = 0x00;

			// A writer goal reports its own end; any other pending command is a complete button press.
			if (!m_AquaPureWriter.HasPendingGoal() && !m_SetPointWriter.HasPendingGoal() && !m_SpaSwitchWriter.HasPendingGoal() && !m_ScheduleWriter.HasPendingGoal())
			{
				ReportCommandSent();
			}
		}
		else
		{
			Signal_AckMessage(acknowledged, static_cast<uint8_t>(0x00));
		}
	}

	void IAQDevice::GoalFinished(bool ok)
	{
		if (ok)
		{
			ReportCommandSent();
			if (m_AquaPureWriter.ValueShown() || m_SetPointWriter.ValueShown())
			{
				ReportCommandConfirmed();
			}
		}
		else
		{
			ReportCommandAbandoned("the controller could not complete the menu steps");
		}
	}

	void IAQDevice::ExpireControlReadyWait()
	{
		// Only time the wait once the sequence has been sent: until then the master has not been
		// asked for anything.
		if (!m_AwaitingControlReady || !m_CommandQueue.empty())
		{
			return;
		}

		if (++m_ControlReadyWaitPolls <= IAQ_CONTROL_READY_POLL_LIMIT)
		{
			return;
		}

		// The master never opened the handshake. Holding the value would leave the command channel
		// busy for good, and would submit a stale value into whichever handshake opened next.
		LogWarning(Channel::Devices, [this]() { return std::format("IAQ ({}): No ControlReady within {} polls - discarding undelivered value '{}'", DeviceId(), IAQ_CONTROL_READY_POLL_LIMIT, m_ControlDataValue); });
		ClearControlValue();

		if (!m_AquaPureWriter.HasPendingGoal() && !m_SetPointWriter.HasPendingGoal() && !m_ScheduleWriter.HasPendingGoal())
		{
			ReportCommandAbandoned("the panel did not ask for the new value");
		}
	}

	void IAQDevice::WatchdogTimeoutOccurred()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::WatchdogTimeoutOccurred", std::source_location::current());

		DropPendingWork("the panel stopped polling the controller");
		ClearControlValue();
		m_IsPolled = false;

		if (m_OpState == OperatingStates::NotPresent)
		{
			// Already determined this id is not present on the bus -- stay quiet.
			return;
		}

		LogWarning(Channel::Devices, [this]() { return std::format("IAQ ({}): Watchdog timeout occurred: state={}, timeout_duration={}s", DeviceId(), magic_enum::enum_name(m_OpState), IAQ_TIMEOUT_DURATION.count()); });

		if (m_OpState == OperatingStates::StartUp)
		{
			if (m_HasReceivedData)
			{
				// Traffic addressed to this id was being received and then stopped -- a
				// genuine fault (the device was present but went silent).
				LogWarning(Channel::Devices, [this]() { return std::format("IAQ ({}): No valid data received during StartUp -> entering FaultHasOccurred", DeviceId()); });
				m_OpState = OperatingStates::FaultHasOccurred;
				Status(Devices::DeviceStatus_FaultOccurred{});
			}
			else
			{
				// This id was never addressed on the bus: the master is not polling an
				// iAqualink2 here (e.g. an emulated id the panel isn't configured for).
				// That is "not present", not a fault -- settle quietly rather than alarm.
				LogInfo(Channel::Devices, [this]() { return std::format("IAQ ({}): No traffic ever addressed to this id -> marking NotPresent (master is not polling an iAqualink2 here)", DeviceId()); });
				m_OpState = OperatingStates::NotPresent;
				Status(Devices::DeviceStatus_Initializing{});
			}
		}
	}

	void IAQDevice::DropPendingWork(std::string_view reason)
	{
		ReportAllCommandsAbandoned(std::string{ reason });

		// Drop everything still in flight: a command must not take effect at some arbitrary
		// later time.
		m_AquaPureWriter.Cancel(*this, DeviceId());
		m_SetPointWriter.Cancel(*this, DeviceId());
		m_SpaSwitchWriter.Cancel(*this, DeviceId());
		m_ScheduleWriter.Cancel(*this, DeviceId());
		if (m_IsNumberDue)
		{
			LogInfo(Channel::Devices, [this]() { return std::format("IAQ ({}): The panel still asks for the number '{}'", DeviceId(), m_ControlDataValue); });
		}
		else if ((0x00 != m_PendingCommand) || IsBusy())
		{
			LogWarning(Channel::Devices, [this, reason]() { return std::format("IAQ ({}): Discarding undelivered command(s): {}", DeviceId(), reason); });
			m_PendingCommand = 0x00;
			m_CommandQueue.clear();
			ClearControlValue();
		}
	}

	void IAQDevice::ClearControlValue()
	{
		m_AwaitingControlReady = false;
		m_IsNumberDue = false;
		m_ControlDataValue.clear();
	}

	void IAQDevice::Signal_ControlDataResponse(const std::string& ascii_data) const
	{
		// Also while the app sends no other replies: the panel takes a missing number as 0.
		if (!IsEmulated() || IsEmulationSuppressed())
		{
			return;
		}

		auto data_msg = std::make_shared<Messages::IAQMessage_ControlDataResponse>(ascii_data);
		if (data_msg)
		{
			LogDebug(Channel::Devices, [this, &ascii_data]() { return std::format("IAQ ({}): Signalling control data response: '{}'", DeviceId(), ascii_data); });
			data_msg->Signal_MessageToSend();
		}
	}

	nlohmann::json IAQDevice::DescribeLivePage() const
	{
		// The message layer changes the NUL at the end of a text to '?'.
		const auto clean = [](std::string_view text)
		{
			std::string cleaned{ text };
			while (cleaned.ends_with('?'))
			{
				cleaned.pop_back();
			}
			return Utility::TrimWhitespace(cleaned);
		};

		auto lines = nlohmann::json::array();
		const auto add = [&lines](std::string line)
		{
			if (!line.empty())
			{
				lines.push_back(std::move(line));
			}
		};

		for (const auto* page : { &m_StatusPage, &m_TableInfo })
		{
			for (std::size_t row = 0; row < page->Size(); ++row)
			{
				add(clean((*page)[row].Text));
			}
		}

		for (const auto& [index, button] : m_PageModel.Buttons())
		{
			using enum Messages::ButtonStatuses;

			if (button.page != m_PageModel.PagesStarted())
			{
				continue;   // from an earlier page
			}

			const bool is_lit = (Off != button.status) && (Unknown != button.status);
			add(std::format("[{}]{}{}", clean(button.name), is_lit ? " " : "", is_lit ? magic_enum::enum_name(button.status) : ""));
		}

		const auto title = clean(m_PageModel.Title());
		return
		{
			{ "page_type", title.empty() ? std::format("Page 0x{:02x}", m_PageModel.PageId()) : title },
			{ "mode", m_PageModel.IsComplete() ? "Normal" : "Updating" },
			{ "lines", std::move(lines) }
		};
	}

	nlohmann::json IAQDevice::DescribeDiagnostics() const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::DescribeDiagnostics", std::source_location::current());

		nlohmann::json j;

		j["device_type"] = "IAQ";
		j["device_id"] = std::format("0x{:02x}", DeviceId().Id()());
		j["operating_state"] = std::string(magic_enum::enum_name(m_OpState));

		j["screen"] = (IsEmulated() && (0 != m_PageModel.PagesStarted())) ? DescribeLivePage() : DescribeScreen();

		j["pending_command"] = std::format("0x{:02x}", m_PendingCommand);
		j["command_queue_depth"] = static_cast<uint32_t>(m_CommandQueue.size());
		j["awaiting_control_ready"] = m_AwaitingControlReady;
		j["control_data_value"] = m_ControlDataValue;
		j["is_emulated"] = IsEmulated();
		j["emulation_suppressed"] = IsEmulationSuppressed();
		j["recent_commands"] = DescribeRecentCommands();
		j["is_running"] = IsRunning();

		return j;
	}

}
// namespace AqualinkAutomate::Devices
