#include <charconv>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <magic_enum/magic_enum.hpp>

#include "logging/logging.h"
#include "devices/onetouch/onetouch_screen_reader.h"
#include "devices/device_status.h"
#include "devices/iaq_device.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "utility/panel_model.h"
#include "utility/spa_switch_assignment.h"
#include "utility/string_manipulation.h"

using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Profiling;

namespace AqualinkAutomate::Devices
{

	namespace
	{
		// The titles that the panel shows to an iAqualink in service mode and timeout mode.
		constexpr std::string_view SERVICE_PAGE_TITLE{ "Service Mode" };
		constexpr std::string_view TIMEOUT_PAGE_TITLE{ "Timeout Mode" };

		// The panel answers a person with this message. It does not show it when it stops the pump by itself
		// (RS-8 Combo REV T, 30 December 2026 and 2 January 2027).
		constexpr std::string_view PUMP_HELD_BY_COOLDOWN_MESSAGE{ "Pump will remain on during heater cool down" };
	}
	// unnamed namespace

	void IAQDevice::Slot_IAQ_Poll([[maybe_unused]] const Messages::IAQMessage_Poll& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_Poll", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this]() { return std::format("IAQ ({}): Received IAQMessage_Poll", DeviceId()); });
		m_IsPolled = true;

		ProcessControllerUpdates(true);

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_Probe(const Messages::JandyMessage_Probe& /*msg*/)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_Probe", std::source_location::current(), UnitColours::Red);

		// The master discovers an AqualinkTouch (0x30-0x33) with a generic Probe (0x00),
		// exactly as it discovers a OneTouch -- so an EMULATED instance must answer the
		// probe for the master to see it and begin the iAQ status/page protocol. A passive
		// (non-emulated) decoder must NOT treat a bare probe as a real device answering
		// (that would mask not-present detection), so this only acts when emulated.
		if (!IsEmulated())
		{
			return;
		}

		LogTrace(Channel::Devices, [this]() { return std::format("IAQ ({}): Received JandyMessage_Probe (emulated -> answering)", DeviceId()); });

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_MainStatus(const Messages::IAQMessage_MainStatus& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_MainStatus", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): Received IAQMessage_MainStatus: {}", DeviceId(), msg.ToString()); });

		ProcessMainStatus(msg);

		EnterNormalOperation("MainStatus");

		ProcessControllerUpdates(false, msg.RawId());

		Restartable::Kick();
	}

	void IAQDevice::EnterNormalOperation(std::string_view source)
	{
		if (!IsAwaitingValidData())
		{
			return;
		}

		LogInfo(Channel::Devices, [this, source]() { return std::format("IAQ ({}): {} received during {} -> entering NormalOperation", DeviceId(), source, magic_enum::enum_name(m_OpState)); });
		m_OpState = OperatingStates::NormalOperation;
		Status(Devices::DeviceStatus_Normal{});
	}

	void IAQDevice::Slot_IAQ_AuxStatus(const Messages::IAQMessage_AuxStatus& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_AuxStatus", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): Received IAQMessage_AuxStatus: {}", DeviceId(), msg.ToString()); });

		ProcessAuxStatus(msg);

		EnterNormalOperation("AuxStatus");

		ProcessControllerUpdates(false, msg.RawId());

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_PageStart(const Messages::IAQMessage_PageStart& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_PageStart", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): Received IAQMessage_PageStart: page_id=0x{:02x}", DeviceId(), msg.PageId()); });

		// Remember which page the master is now pushing -- the spa-switch writer page-GATES on this
		// (0x3b = the 4-Function detail) so it never issues a row-select/commit off that page. This
		// also invalidates the accumulated Schedule-list title/rows and the device-picker rows.
		m_PageModel.OnPageStart(msg.PageId());
		m_TableInfo.Clear();

		m_SM_PageUpdate.process_event(Utility::ScreenDataPageUpdaterImpl::evSequenceStart());
		m_SM_PageUpdate.process_event(Utility::ScreenDataPageUpdaterImpl::evClear());

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_PageMessage(const Messages::IAQMessage_PageMessage& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_PageMessage", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): Received IAQMessage_PageMessage: line_id={}, content='{}'", DeviceId(), msg.LineId(), msg.Line()); });

		if (IAQ_STATUS_PAGE_LINES <= msg.LineId())
		{
			LogWarning(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): PageMessage for unsupported line: line_id={} (max={}), content='{}'", DeviceId(), msg.LineId(), IAQ_STATUS_PAGE_LINES - 1, msg.Line()); });
		}
		else
		{
			m_SM_PageUpdate.process_event(Utility::ScreenDataPageUpdaterImpl::evUpdate(msg.LineId(), msg.Line()));
		}

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_PageEnd(const Messages::IAQMessage_PageEnd& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_PageEnd", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this]() { return std::format("IAQ ({}): Received IAQMessage_PageEnd", DeviceId()); });

		m_SM_PageUpdate.process_event(Utility::ScreenDataPageUpdaterImpl::evSequenceEnd());
		m_PageModel.OnPageEnd();
		EnterNormalOperation("A page");

		if ((nullptr != m_DataHub) && msg.PanelTime().has_value())
		{
			m_DataHub->NotePanelClock(msg.PanelTime().value());
		}

		// A completed Schedule list page -> parse the accumulated rows into the
		// controller-schedule store (the /api/controller/schedules source).
		if (IAQ_SCHEDULE_PAGE_ID == m_PageModel.PageId())
		{
			PublishSchedulePage();
			m_ScheduleWriter.NoteListPublished();
		}
		else if (IAQ_PROGRAM_GROUP_PAGE_ID == m_PageModel.PageId())
		{
			PublishProgramGroupPage();
		}
		else if ((IAQ::FREEZE_PROTECTION_PAGE_ID == m_PageModel.PageId()) && (nullptr != m_DataHub) && m_DataHub->IsSystemTemperatureUnitKnown())
		{
			constexpr int MAXIMUM_DEGREES{ 99 };
			if (const auto degrees = OneTouch::FirstNumber(m_StatusPage[0].Text); degrees.has_value() && (degrees.value() <= MAXIMUM_DEGREES))
			{
				m_DataHub->FreezeProtectPoint(Kernel::FromPanelDegrees(*m_DataHub, static_cast<uint8_t>(degrees.value())));
			}
		}

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::PublishSchedulePage() const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::PublishSchedulePage", std::source_location::current(), UnitColours::Red);

		if (nullptr == m_ControllerScheduleStore)
		{
			return;
		}

		// Derive the program group from the page title. The controller labels it
		// "Schedule Group A"/"B"; a custom label (owner manual 6.12) replaces the
		// group token, so strip the known "Schedule Group "/"Schedule " prefix and
		// keep whatever remains as the group name.
		std::string group = Utility::TrimWhitespace(m_PageModel.Title());
		for (const std::string_view prefix : { std::string_view{ "Schedule Group " }, std::string_view{ "Schedule " } })
		{
			if (group.starts_with(prefix))
			{
				group = group.substr(prefix.size());
				break;
			}
		}

		std::vector<Scheduling::ControllerSchedule> schedules;
		for (const auto& [ordinal, text] : m_PageModel.ScheduleRows())
		{
			auto parsed = IAQ::ParseScheduleRow(text);
			if (!parsed.has_value())
			{
				LogDebug(Channel::Devices, [this, &ordinal, &text]() { return std::format("IAQ ({}): schedule row {} not parseable: '{}'", DeviceId(), ordinal, text); });
				continue;
			}

			parsed->group = group;
			// Stable per-slot id so the UI can key rows across reads (group + ordinal).
			parsed->id = std::format("iaq-{}-{}", group.empty() ? "?" : group, ordinal);
			parsed->name = parsed->target;
			schedules.push_back(std::move(parsed.value()));
		}

		LogInfo(Channel::Devices, [this, &schedules, &group]() { return std::format("IAQ ({}): parsed {} controller schedule(s) from group '{}'", DeviceId(), schedules.size(), group); });
		m_ControllerScheduleStore->Replace(Scheduling::ControllerScheduleStatus::Available, std::move(schedules), group);
	}

	void IAQDevice::PublishProgramGroupPage() const
	{
		if (nullptr == m_ControllerScheduleStore)
		{
			return;
		}

		// Only the "Auto Switch Disabled" wording has been captured. "Enabled" is its expected
		// counterpart; any other wording leaves the state unknown rather than guessing.
		constexpr uint8_t AUTO_SWITCH_BUTTON{ 2 };
		std::optional<bool> auto_switch;
		if (const auto button = m_PageModel.Buttons().find(AUTO_SWITCH_BUTTON); m_PageModel.Buttons().end() != button)
		{
			const std::string name = Utility::TrimWhitespace(button->second.name);
			if (name.starts_with("Auto Switch") && name.ends_with("Disabled")) { auto_switch = false; }
			else if (name.starts_with("Auto Switch") && name.ends_with("Enabled")) { auto_switch = true; }
		}
		m_ControllerScheduleStore->SetAutoSwitch(auto_switch);
	}

	void IAQDevice::Slot_IAQ_PageContinue([[maybe_unused]] const Messages::IAQMessage_PageContinue& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_PageContinue", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this]() { return std::format("IAQ ({}): Received IAQMessage_PageContinue", DeviceId()); });

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::ReportChlorinatorSetpoint(std::string_view button_name) const
	{
		if ((IAQ_AQUAPURE_PAGE_ID != m_PageModel.PageId()) || (nullptr == m_DataHub))
		{
			return;
		}

		// "Pool 70%" or "Spa 30%"
		const auto text = Utility::TrimWhitespace(button_name);
		const auto report = [this, &text](std::string_view label, Kernel::BodyOfWaterIds body)
		{
			if (!text.starts_with(label) || !text.ends_with('%'))
			{
				return;
			}

			uint8_t percentage{ 0 };
			const auto* first = text.data() + label.size();
			const auto* last = text.data() + text.size() - 1;
			if (const auto [end, error] = std::from_chars(first, last, percentage); (std::errc{} != error) || (last != end) || (percentage > 100))
			{
				return;
			}

			m_DataHub->ShowReportedChlorinatorSetpoint(body, percentage);
		};

		report("Pool ", Kernel::BodyOfWaterIds::Pool);
		report("Spa ", Kernel::BodyOfWaterIds::Spa);
	}

	void IAQDevice::ReportSecondPoolSetpoint(std::string_view button_name) const
	{
		if ((IAQ::ONE_BODY_SET_POINTS_PAGE_ID != m_PageModel.PageId()) || (nullptr == m_DataHub) || !m_DataHub->IsSystemTemperatureUnitKnown())
		{
			return;
		}

		constexpr int MAXIMUM_DEGREES{ 104 };
		if (const auto degrees = IAQ::SecondPoolDegrees(button_name); degrees.has_value() && (degrees.value() > 0) && (degrees.value() <= MAXIMUM_DEGREES))
		{
			m_DataHub->PoolTempSetpoint2(Kernel::FromPanelDegrees(*m_DataHub, static_cast<uint8_t>(degrees.value())));
		}
	}

	void IAQDevice::Slot_IAQ_PageButton(const Messages::IAQMessage_PageButton& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_PageButton", std::source_location::current(), UnitColours::Red);

		LogDebug(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): Received IAQMessage_PageButton: index={}, name='{}', type={}, status={}",
			DeviceId(), msg.ButtonIndex(), msg.ButtonName(), magic_enum::enum_name(msg.ButtonType()), magic_enum::enum_name(msg.ButtonStatus())); });

		// Retain the live button table (index -> name + status) for the CURRENT page so
		// DeviceActuator can resolve a logical aux to its on-screen button index by name.
		// A named button refreshes its entry; an empty/blank name clears that slot so a
		// stale name can't be matched after the page changes.
		if (Utility::TrimWhitespace(msg.ButtonName()).empty())
		{
			m_PageModel.EraseButton(msg.ButtonIndex());
		}
		else
		{
			m_PageModel.UpsertButton(msg.ButtonIndex(), msg.ButtonName(), msg.ButtonStatus());
			ReportChlorinatorSetpoint(msg.ButtonName());
			ReportSecondPoolSetpoint(msg.ButtonName());
		}

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_TitleMessage(const Messages::IAQMessage_TitleMessage& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_TitleMessage", std::source_location::current(), UnitColours::Red);

		LogDebug(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): Received IAQMessage_TitleMessage: title='{}'", DeviceId(), msg.Title()); });

		// The Schedule list page's title carries the program group ("Schedule Group
		// A"/"B" or a custom label); retain it for PublishSchedulePage() on PageEnd.
		m_PageModel.SetTitle(msg.Title());

		if (m_DataHub && ((SERVICE_PAGE_TITLE == msg.Title()) || (TIMEOUT_PAGE_TITLE == msg.Title())))
		{
			m_DataHub->NoteIAqualinkServicePage();
		}

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_TableMessage(const Messages::IAQMessage_TableMessage& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_TableMessage", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): Received IAQMessage_TableMessage: group={}, row={}, content='{}'", DeviceId(), msg.Group(), msg.Row(), msg.Line()); });

		if (IAQ_MESSAGE_TABLE_LINES <= msg.Row())
		{
			LogWarning(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): TableMessage for unsupported row: row={} (max={}), content='{}'", DeviceId(), msg.Row(), IAQ_MESSAGE_TABLE_LINES - 1, msg.Line()); });
		}
		else if (0x00 == msg.Group())
		{
			m_TableInfo[msg.Row()].Text = msg.Line();
		}

		// The Help page has the type, the revision and the part number of the panel.
		if ((nullptr != m_DataHub) && (IAQ_HELP_PAGE_ID == m_PageModel.PageId()) && (0x00 == msg.Group()))
		{
			Utility::NotePanelDetail(m_DataHub->EquipmentVersions, msg.Line());
		}

		// On the Schedule list page, each program entry is one row (from 1). PageEnd parses them.
		if (IAQ_SCHEDULE_PAGE_ID == m_PageModel.PageId())
		{
			m_PageModel.SetScheduleRow(msg.Row(), msg.Line());
		}

		// On the schedule editor's device picker, the selectable equipment are the group-0
		// rows (row 0 = the "Devices" header). The schedule writer reads
		// these to decide whether the target device is visible on the current picker page.
		if (IAQ_DEVICE_PICKER_PAGE_ID == m_PageModel.PageId() && 0x00 == msg.Group() && 0x00 != msg.Row())
		{
			m_PageModel.SetDevicePickerRow(msg.Row(), msg.Line());
		}

		// Spa-side switch button assignments appear on the iAQ "Spa Remotes" config page as
		// group-0x00 table rows "<switch>:<button>\t<function>" (the function picker is group
		// 0x01). Decode them into the controller-agnostic DataHub map. The parser only accepts the
		// "N:M <function>" shape, so non-assignment group-0 rows are safely ignored.
		if ((nullptr != m_DataHub) && (0x00 == msg.Group()))
		{
			if (const auto assignment = Utility::ParseSpaSwitchAssignmentLine(msg.Line()))
			{
				m_DataHub->SetSpaSwitchAssignment(assignment->switch_number, assignment->button_number, assignment->function);
				LogDebug(Channel::Devices, [this, &assignment]() { return std::format("IAQ ({}): spa-switch assignment {}:{} -> '{}'", DeviceId(), assignment->switch_number, assignment->button_number, assignment->function); });
			}
		}

		// Group-0x01 rows are the device/function PICKER on the 4-Function Spa Switch detail. The
		// spa-switch writer reads + scrolls these to find the target function, then commits at its
		// slot. Row 0 is the "Devices /" header = the start of a fresh picker batch (clear so a
		// scrolled page replaces, not accumulates); rows 1..N are the functions at those slots.
		if (0x01 == msg.Group())
		{
			if (0x00 == msg.Row())
			{
				m_PageModel.ClearSpaSwitchPickerRows();
			}
			else
			{
				// The row text carries a trailing NUL terminator that the message layer sanitises to
				// '?'; drop it (and anything after) so the picker function compares cleanly. Function
				// names contain no '?', so truncating at the first one is safe.
				std::string function = msg.Line();
				if (const auto q = function.find('?'); q != std::string::npos) { function.erase(q); }
				m_PageModel.SetSpaSwitchPickerRow(msg.Row(), Utility::TrimWhitespace(function));
			}
		}

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_MessageLong(const Messages::IAQMessage_MessageLong& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_MessageLong", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): Received IAQMessage_MessageLong: {}", DeviceId(), msg.ToString()); });

		// The panel uses these also to refuse a value, and then nothing else shows the reason.
		if (!msg.Text().empty())
		{
			LogInfo(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): The panel shows the message '{}'", DeviceId(), msg.Text()); });
		}

		if ((nullptr != m_DataHub) && msg.Text().contains(PUMP_HELD_BY_COOLDOWN_MESSAGE))
		{
			m_DataHub->NoteFilterPumpCommandedOff();
		}

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_StartUp([[maybe_unused]] const Messages::IAQMessage_StartUp& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_StartUp", std::source_location::current(), UnitColours::Red);

		LogInfo(Channel::Devices, [this]() { return std::format("IAQ ({}): Received IAQMessage_StartUp - controller startup notification", DeviceId()); });
		m_ScheduleWriter.NoteSessionRestarted(*this, DeviceId());

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_ControlReady([[maybe_unused]] const Messages::IAQMessage_ControlReady& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_ControlReady", std::source_location::current(), UnitColours::Red);

		LogInfo(Channel::Devices, [this]() { return std::format("IAQ ({}): Received IAQMessage_ControlReady", DeviceId()); });

		if (m_AwaitingControlReady && !m_ControlDataValue.empty())
		{
			LogInfo(Channel::Devices, [this]() { return std::format("IAQ ({}): Sending control data response: '{}'", DeviceId(), m_ControlDataValue); });
			Signal_ControlDataResponse(m_ControlDataValue);
			ClearControlValue();

			// A writer goal reports its own end; otherwise this value completes a setpoint command.
			if (!m_AquaPureWriter.HasPendingGoal() && !m_ScheduleWriter.HasPendingGoal())
			{
				ReportCommandSent();
			}
		}
		else
		{
			ProcessControllerUpdates();
		}

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_CommandReady([[maybe_unused]] const Messages::IAQMessage_CommandReady& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_CommandReady", std::source_location::current(), UnitColours::Red);

		LogInfo(Channel::Devices, [this]() { return std::format("IAQ ({}): Received IAQMessage_CommandReady", DeviceId()); });

		ProcessControllerUpdates();

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_OneTouchStatus(const Messages::IAQMessage_OneTouchStatus& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_OneTouchStatus", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this, &msg]() { return std::format("IAQ ({}): Received IAQMessage_OneTouchStatus: {}", DeviceId(), msg.ToString()); });

		if (!msg.Buttons().empty())
		{
			std::vector<Kernel::OneTouchButton> buttons;
			buttons.reserve(msg.Buttons().size());
			for (const auto& button : msg.Buttons())
			{
				buttons.push_back(Kernel::OneTouchButton{ .Id = button.id, .Label = button.name, .IsOn = button.is_on });
			}
			m_DataHub->OneTouchButtons(std::move(buttons));
		}

		ProcessControllerUpdates(false, msg.RawId());

		Restartable::Kick();
	}

	void IAQDevice::Slot_IAQ_Heartbeat([[maybe_unused]] const Messages::IAQMessage_Heartbeat& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDevice::Slot_IAQ_Heartbeat", std::source_location::current(), UnitColours::Red);

		LogTrace(Channel::Devices, [this]() { return std::format("IAQ ({}): Received IAQMessage_Heartbeat", DeviceId()); });

		// The IAQ device responds to Heartbeat (0x53) with a constant
		// presence beacon ACK: Type=0x1f, Command=0x00.  This differs from
		// IAQ_Poll (0x30) which can carry commands.
		Signal_AckMessage(static_cast<uint8_t>(0x1f), static_cast<uint8_t>(0x00));

		// A heartbeat proves a real (non-emulated) iAqualink2 is alive and present.
		// Its rich status (MainStatus/AuxStatus) is carried on the AqualinkTouch 0x33
		// side, not here on 0xA0-0xA3, so the heartbeat is the only start-up signal a
		// snooped 0xa3 device ever sees. Treat it as valid activity so the device
		// reaches NormalOperation instead of sitting in StartUp until the watchdog
		// eventually faults it (which is exactly the "IAQ didn't start up properly"
		// symptom on a system with a real iAqualink2).
		if (!IsEmulated() && IsAwaitingValidData())
		{
			LogInfo(Channel::Devices, [this]() { return std::format("IAQ ({}): Heartbeat received during {} -> entering NormalOperation", DeviceId(), magic_enum::enum_name(m_OpState)); });
			m_OpState = OperatingStates::NormalOperation;
			Status(Devices::DeviceStatus_Normal{});
		}

		Restartable::Kick();

		// Distinguish the two IAQ ids that share this handler: the AqualinkTouch 0x33
		// side carries MainStatus and renders a System Status page (and must KEEP it
		// even if a heartbeat arrives), whereas the heartbeat-only 0xA3 cloud interface
		// never sees a MainStatus -- render its Cloud Link page from the heartbeat so it
		// shows live link liveness instead of the constructor-default Page_Unknown.
		if (!m_HasReceivedMainStatus)
		{
			RenderCloudLinkScreen();
		}
	}

}
// namespace AqualinkAutomate::Devices
