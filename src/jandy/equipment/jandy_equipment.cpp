#include <algorithm>
#include <format>
#include <functional>
#include <numeric>
#include <optional>
#include <source_location>
#include <utility>

#include <magic_enum/magic_enum.hpp>
#include <magic_enum/magic_enum_utility.hpp>

#include "equipment/equipment_status.h"
#include "devices/aquarite_device.h"
#include "devices/capabilities/emulated.h"
#include "devices/chemlink_device.h"
#include "devices/epump_device.h"
#include "devices/heater_device.h"
#include "devices/iaq_device.h"
#include "devices/iaq_direct_device.h"
#include "devices/keypad_device.h"
#include "devices/laminar_controller_device.h"
#include "devices/lights_device.h"
#include "devices/remote_power_center_device.h"
#include "devices/onetouch_device.h"
#include "devices/pda_device.h"
#include "devices/serial_adapter_device.h"
#include "devices/spaside_remote_device.h"
#include "equipment/jandy_equipment.h"
#include "equipment/master_traffic_snoop.h"
#include "formatters/jandy_device_formatters.h"
#include "formatters/stats_counter_formatter.h"
#include "messages/jandy_message_ack.h"
#include "messages/jandy_message_message.h"
#include "messages/jandy_message_message_long.h"
#include "messages/jandy_message_probe.h"
#include "messages/jandy_message_status.h"
#include "messages/jandy_message_unknown.h"
#include "messages/chemlink/chemlink_message_response.h"
#include "messages/chemlink/chemlink_message_settings.h"
#include "messages/epump/epump_message_status.h"
#include "messages/epump/epump_message_rpm.h"
#include "messages/epump/epump_message_watts.h"
#include "messages/heater/heater_message_request.h"
#include "messages/heater/heater_message_status.h"
#include "messages/light/light_message_status.h"
#include "messages/aquarite/aquarite_message_getid.h"
#include "messages/aquarite/aquarite_message_percent.h"
#include "messages/aquarite/aquarite_message_ppm.h"
#include "messages/iaq/iaq_message_aux_status.h"
#include "messages/iaq/iaq_message_command_ready.h"
#include "messages/iaq/iaq_message_control_ready.h"
#include "messages/iaq/iaq_message_heartbeat.h"
#include "messages/iaq/iaq_message_main_status.h"
#include "messages/iaq/iaq_message_message_long.h"
#include "messages/iaq/iaq_message_onetouch_status.h"
#include "messages/iaq/iaq_message_page_button.h"
#include "messages/iaq/iaq_message_page_continue.h"
#include "messages/iaq/iaq_message_page_end.h"
#include "messages/iaq/iaq_message_page_message.h"
#include "messages/iaq/iaq_message_page_start.h"
#include "messages/iaq/iaq_message_poll.h"
#include "messages/iaq/iaq_message_startup.h"
#include "messages/iaq/iaq_message_table_message.h"
#include "messages/iaq/iaq_message_title_message.h"
#include "messages/pda/pda_message_clear.h"
#include "messages/pda/pda_message_highlight.h"
#include "messages/pda/pda_message_highlight_chars.h"
#include "messages/pda/pda_message_shiftlines.h"
#include "messages/serial_adapter/serial_adapter_message_dev_ready.h"
#include "messages/serial_adapter/serial_adapter_message_dev_status.h"
#include "startup/jandy_panel_features.h"
#include "types/jandy_types.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Equipment
{
	JandyEquipment::JandyEquipment(Kernel::HubLocator& hub_locator, bool decode_to_master, std::vector<Devices::JandyLightRelay> light_relays) :
		IEquipment(),
		IStatusPublisher(Equipment::EquipmentStatus_Unknown{}),
		m_HubLocator(hub_locator),
		m_DecodeToMaster(decode_to_master),
		m_LightRelays(std::move(light_relays))
	{
		m_DataHub = m_HubLocator.Find<Kernel::DataHub>();
		m_EquipmentHub = m_HubLocator.Find<Kernel::EquipmentHub>().get();
		m_StatsHub = m_HubLocator.Find<Kernel::StatisticsHub>();

		magic_enum::enum_for_each<Messages::JandyMessageIds>([this](auto id)
			{
				constexpr auto value = decltype(id)::value;
				m_StatsHub->MessageCounts[value] = 0;
			}
		);

		ConnectIdentify<
			Messages::JandyMessage_Ack,
			Messages::JandyMessage_Message,
			Messages::JandyMessage_MessageLong,
			Messages::JandyMessage_Probe,
			Messages::JandyMessage_Status,
			Messages::JandyMessage_Unknown,
			Messages::ChemlinkMessage_Response,
			Messages::ChemlinkMessage_Settings,
			Messages::EPumpMessage_Status,
			Messages::EPumpMessage_Stop,
			Messages::EPumpMessage_RPM,
			Messages::EPumpMessage_Watts,
			Messages::HeaterMessage_Request,
			Messages::HeaterMessage_Status,
			Messages::LightMessage_Status,
			Messages::AquariteMessage_GetId,
			Messages::AquariteMessage_Percent,
			Messages::AquariteMessage_PPM,
			Messages::IAQMessage_AuxStatus,
			Messages::IAQMessage_CommandReady,
			Messages::IAQMessage_ControlReady,
			Messages::IAQMessage_Heartbeat,
			Messages::IAQMessage_MainStatus,
			Messages::IAQMessage_MessageLong,
			Messages::IAQMessage_OneTouchStatus,
			Messages::IAQMessage_PageButton,
			Messages::IAQMessage_PageContinue,
			Messages::IAQMessage_PageEnd,
			Messages::IAQMessage_PageMessage,
			Messages::IAQMessage_PageStart,
			Messages::IAQMessage_Poll,
			Messages::IAQMessage_StartUp,
			Messages::IAQMessage_TableMessage,
			Messages::IAQMessage_TitleMessage,
			Messages::PDAMessage_Clear,
			Messages::PDAMessage_Highlight,
			Messages::PDAMessage_HighlightChars,
			Messages::PDAMessage_ShiftLines,
			Messages::SerialAdapterMessage_DevReady,
			Messages::SerialAdapterMessage_DevStatus
		>();

		m_MessageConnections.push_back(Messages::JandyMessage_Ack::GetPublisher()->connect(
			[this](std::reference_wrapper<const Messages::JandyMessage_Ack> reply)
			{
				// Not AckType(): it gives the same value for each type that it does not know.
				std::vector<std::uint8_t> contents;
				if (reply.get().SerializeContents(contents) && (2 <= contents.size()))
				{
					// Only on a network link: a replayed recording does not have the speed of the bus.
					const auto sent_at = m_DataHub->IsNetworkLink ? std::optional{ LateReplyGuard::Clock::now() } : std::nullopt;
					m_LateReplyGuard.OnReplySent(contents[0], contents[1], sent_at);
					m_LateArrivalDetector.OnReplySent();
				}
			}));

		m_MessageConnections.push_back(Messages::JandyMessage_Unknown::GetSignal()->connect(std::bind_front(&JandyEquipment::DisplayUnknownMessages, this)));
	}

	JandyEquipment::~JandyEquipment()
	{
		for (const auto& connection : m_MessageConnections)
		{
			connection.disconnect();
		}

		// The end-of-life statistics logging below formats strings (std::format can
		// throw std::bad_alloc / std::format_error). A destructor must not let an
		// exception escape, so guard the diagnostic logging and swallow any failure.
		try
		{
			magic_enum::enum_for_each<Messages::JandyMessageIds>([this](Messages::JandyMessageIds id)
				{
					LogInfo(Channel::Devices, [this, id] { return std::format("Stats: processed {} messages of type {}", m_StatsHub->MessageCounts[id], magic_enum::enum_name(id)); });
				}
			);

			LogInfo(
				Channel::Equipment,
				[this]
				{
					return std::format("Stats: {} total messages received",
						std::accumulate(m_StatsHub->MessageCounts.cbegin(), m_StatsHub->MessageCounts.cend(), static_cast<uint64_t>(0), [](const uint64_t previous, const decltype(m_StatsHub->MessageCounts)::value_type& elem)
						{
							return previous + elem.second.Count();
						}));
				}
			);
		}
		catch (...)
		{
			// Deliberately swallow: statistics logging is best-effort and a
			// destructor must remain non-throwing.
		}
	}

	bool JandyEquipment::IsEmulatedIAqualink(const Interfaces::IDeviceIdentifier& device_id)
	{
		return std::ranges::any_of(EmulatedDevices(), [&device_id](const EmulatedDevice& candidate)
			{
				return candidate.emulated->IsEmulated() && (candidate.device->DeviceId() == device_id);
			});
	}

	void JandyEquipment::SuppressEmulatedIAqualinks()
	{
		for (const auto& [device, emulated] : EmulatedDevices())
		{
			if (!emulated->IsEmulationActive())
			{
				continue;
			}
			if (const auto* iaq = dynamic_cast<const Devices::IAQDevice*>(device); (nullptr != iaq) && (iaq->DeviceId().Id()() != m_FastTouchPanel))
			{
				LogNotify(Channel::Equipment, [iaq] { return std::format("There is a real iAqualink on the bus; the app stops its emulated iAqualink ({})", iaq->DeviceId()); });

				// Not HandleEmulationCollision(): that moves the emulation to a different
				// address, and the aim here is to have no emulated iAqualink at all.
				emulated->SuppressEmulation();
			}
		}
	}

	bool JandyEquipment::KeepFastTouchPanel() const
	{
		using namespace Jandy::Startup;

		const auto selected = m_DataHub->PanelFeatures.fast_touch_panel;
		if (Kernel::FeatureSwitch::Auto != selected)
		{
			return Kernel::FeatureSwitch::On == selected;
		}

		// If the app also added the 0xA0 half, the panel can already send the pages of the real
		// iAqualink to this unit. That the panel stops this when only one half stops is not proved.
		return IsFeatureOn(selected, PanelFeature::FastTouchPanel, m_DataHub->EquipmentVersions.FirmwareRevision(), m_DataHub->HasRealIAqualink)
			&& !m_EquipmentHub->DeviceExists(Devices::JandyDeviceType{ Devices::JandyDeviceId{ FastTouchAddress::DirectHalf(*m_FastTouchPanel) } });
	}

	void JandyEquipment::LimitExtraPanels() const
	{
		if (!m_FastTouchPanel.has_value())
		{
			return;
		}

		const auto features = SelectedDirectFeatures();
		const bool keep_panel = KeepFastTouchPanel();
		const bool keep_direct = keep_panel && features.IsAnyOn();

		m_EquipmentHub->ForEachDevice([&](Interfaces::IDevice& device)
			{
				if (auto* direct = dynamic_cast<Devices::IAQDirectDevice*>(&device); nullptr != direct)
				{
					direct->LimitFeatures(features);
					if (!keep_direct)
					{
						direct->SuppressEmulation();
					}
				}
				else if (auto* panel = dynamic_cast<Devices::IAQDevice*>(&device); (nullptr != panel) && (panel->DeviceId().Id()() == m_FastTouchPanel) && !keep_panel)
				{
					panel->SuppressEmulation();
				}
			});
	}

	void JandyEquipment::DetectRealIAqualink(const Messages::JandyMessage& message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("JandyEquipment::DetectRealIAqualink", std::source_location::current());

		using enum Messages::JandyMessageIds;

		if (Ack == message.Id())
		{
			// An ACK does not name its sender: it belongs to the message immediately before it.
			if (m_AwaitingIAqualinkAckFrom.has_value())
			{
				const bool is_real = (++m_IAqualinkExchanges[*m_AwaitingIAqualinkAckFrom] >= REAL_IAQUALINK_EXCHANGES);
				m_AwaitingIAqualinkAckFrom.reset();

				if (is_real && !m_DataHub->HasRealIAqualink && !m_DataHub->PresenceGatingDisabled)
				{
					m_DataHub->HasRealIAqualink = true;
					OnRealIAqualinkFound();
				}
			}

			// Do this on each ACK, because auto-startup can add an emulated iAqualink later.
			if (m_DataHub->HasRealIAqualink)
			{
				SuppressEmulatedIAqualinks();
			}
			return;
		}

		// There was no ACK for the last poll or heartbeat, so start the count for that address again.
		if (m_AwaitingIAqualinkAckFrom.has_value())
		{
			m_IAqualinkExchanges.erase(*m_AwaitingIAqualinkAckFrom);
			m_AwaitingIAqualinkAckFrom.reset();
		}

		// The master polls the 0x30-0x33 half of an iAqualink, and sends a heartbeat to the
		// 0xA0-0xA3 half. It can send a poll to an address where there is no device, but then
		// there is no ACK.
		const auto device_class = message.Destination().Class();
		const bool is_iaqualink_exchange =
			((IAQ_Poll == message.Id()) && (Devices::DeviceClasses::AqualinkTouch == device_class)) ||
			((IAQ_Heartbeat == message.Id()) && (Devices::DeviceClasses::IAQ == device_class));

		// Some serial adapters echo what the app sends, so do not count our own replies.
		if (is_iaqualink_exchange && !IsEmulatedIAqualink(message.Destination()))
		{
			m_AwaitingIAqualinkAckFrom = message.Destination().Id()();
		}
	}

	void JandyEquipment::DetectPowerCenters(const Messages::JandyMessage& message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("JandyEquipment::DetectPowerCenters", std::source_location::current());

		const auto asked = std::exchange(m_AwaitingPowerCenter, std::nullopt);

		if (Messages::JandyMessageIds::Ack == message.Id())
		{
			if (!asked.has_value() || (++m_PowerCenterExchanges[*asked] != POWER_CENTER_EXCHANGES))
			{
				return;
			}

			// Address 0x28 is power center B, and 0x2A is D. The fourth address has no auxillaries.
			constexpr std::uint8_t FIRST_ADDRESS{ 0x28 };
			const auto index = static_cast<std::size_t>(*asked - FIRST_ADDRESS + 1);
			if (index < m_DataHub->AnsweringPowerCenters.size())
			{
				m_DataHub->AnsweringPowerCenters[index] = true;
				LogInfo(Channel::Equipment, std::format("The remote power center {} (0x{:02x}) answers the controller", static_cast<char>('A' + index), *asked));
			}
			return;
		}

		if (asked.has_value())
		{
			m_PowerCenterExchanges.erase(*asked);
		}

		if (Devices::DeviceClasses::RemotePowerCenter == message.Destination().Class())
		{
			m_AwaitingPowerCenter = message.Destination().Id()();
		}
	}

	void JandyEquipment::OnRealIAqualinkFound() const
	{
		using namespace Jandy::Startup;

		if (m_FastTouchPanel.has_value() && !KeepFastTouchPanel())
		{
			LogNotify(Channel::Equipment, "There is a real iAqualink on the bus; the app stops the AqualinkTouch that it added for faster commands, because it can take the status pages of the real one");
		}
		LimitExtraPanels();

		const auto revision = m_DataHub->EquipmentVersions.FirmwareRevision();
		std::string selected_features;
		for (const auto& selectable : SelectableFeatures())
		{
			if (DisturbsRealIAqualink(selectable.feature, revision) && (Kernel::FeatureSwitch::On == m_DataHub->PanelFeatures.*selectable.selected))
			{
				selected_features += std::format("{}--{}", selected_features.empty() ? "" : ", ", selectable.option);
			}
		}
		if (!selected_features.empty())
		{
			LogWarning(Channel::Equipment, std::format("There is a real iAqualink on the bus. The features that you turned on ({}) can take its status pages, and its phone app can then show the pool as offline. If this occurs, set these options to auto or off", selected_features));
		}
	}

	Devices::DirectPanelFeatures JandyEquipment::SelectedDirectFeatures() const
	{
		using Jandy::Startup::PanelFeature;

		const auto revision = m_DataHub->EquipmentVersions.FirmwareRevision();
		const auto is_on = [&](Kernel::FeatureSwitch selected, PanelFeature feature) { return Jandy::Startup::IsFeatureOn(selected, feature, revision, m_DataHub->HasRealIAqualink); };
		const auto& selected = m_DataHub->PanelFeatures;
		return
		{
			.setpoints = is_on(selected.direct_setpoints, PanelFeature::DirectSetpoints),
			.switching = is_on(selected.direct_switching, PanelFeature::DirectSwitching),
			.change_notices = is_on(selected.change_notices, PanelFeature::ChangeNotices),
			.lights = is_on(selected.direct_lights, PanelFeature::DirectLights)
		};
	}

	bool JandyEquipment::CanAddExtraPanels() const
	{
		if (m_FastTouchPanel.has_value() || !m_DataHub)
		{
			return false;
		}

		switch (m_DataHub->PanelFeatures.fast_touch_panel)
		{
		case Kernel::FeatureSwitch::On:
			return true;

		case Kernel::FeatureSwitch::Auto:
		{
			// Each more address is one more place for a late reply, so do not add one if the app already
			// emulates an AqualinkTouch. A replay has no panel to send to.
			bool has_touch_panel{ false };
			m_EquipmentHub->ForEachDevice([&has_touch_panel](const Interfaces::IDevice& device)
				{
					const auto* iaq = dynamic_cast<const Devices::IAQDevice*>(&device);
					has_touch_panel = has_touch_panel || ((nullptr != iaq) && iaq->IsEmulationActive() && (Devices::DeviceClasses::AqualinkTouch == iaq->DeviceId().Class()));
				});
			return !m_DataHub->IsReplay && !has_touch_panel;
		}

		case Kernel::FeatureSwitch::Off:
		default:
			return false;
		}
	}

	void JandyEquipment::ReportPanelFeatures()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("JandyEquipment::ReportPanelFeatures", std::source_location::current());

		using namespace Jandy::Startup;

		const auto revision = m_DataHub ? m_DataHub->EquipmentVersions.FirmwareRevision() : std::string{};
		const bool has_real_iaqualink = m_DataHub && m_DataHub->HasRealIAqualink;
		if (((revision == m_ReportedRevision) && (has_real_iaqualink == m_ReportedWithRealIAqualink)) || !ParsePanelRevision(revision).has_value())
		{
			return;
		}
		m_ReportedRevision = revision;
		m_ReportedWithRealIAqualink = has_real_iaqualink;

		std::string list;
		for (const auto& [feature, id, name, option, selected] : SelectableFeatures())
		{
			const auto feature_switch = m_DataHub->PanelFeatures.*selected;
			const bool is_on = IsFeatureOn(feature_switch, feature, revision, has_real_iaqualink);
			std::string reason;
			if (Kernel::FeatureSwitch::Off != feature_switch)
			{
				if (FeatureSupport::TooOld == SupportFor(feature, revision))
				{
					reason = std::format(", needs REV {}", MinimumRevision(feature));
				}
				else if (has_real_iaqualink && DisturbsRealIAqualink(feature, revision))
				{
					reason = is_on ? ", beside a real iAqualink" : ", because of the real iAqualink";
				}
			}
			list += std::format("{}{} ({}{})", list.empty() ? "" : ", ", name, is_on ? "on" : "off", reason);
		}
		LogInfo(Channel::Equipment, std::format("Features for a panel with {}: {}", revision, list));
	}

	void JandyEquipment::AddExtraPanels(const Messages::JandyMessage& message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("JandyEquipment::AddExtraPanels", std::source_location::current());

		using namespace Jandy::Startup;

		if (!CanAddExtraPanels())
		{
			return;
		}

		m_FastTouchAddress.OnMessage(message.Destination(), message.Id());

		const auto revision = m_DataHub->EquipmentVersions.FirmwareRevision();
		const auto& selected = m_DataHub->PanelFeatures;
		// The revision also selects the features of the 0xA0 half, so wait for it in each case.
		if (!ParsePanelRevision(revision).has_value() || !IsFeatureOn(selected.fast_touch_panel, PanelFeature::FastTouchPanel, revision, m_DataHub->HasRealIAqualink))
		{
			return;
		}

		// The controller treats 0x30+n and 0xA0+n as one unit, so both must be free.
		const auto address = std::ranges::find_if(FastTouchAddress::CANDIDATES, [this](std::uint8_t candidate)
			{
				return m_FastTouchAddress.IsFree(candidate)
					&& !m_EquipmentHub->DeviceExists(Devices::JandyDeviceType{ Devices::JandyDeviceId{ candidate } })
					&& !m_EquipmentHub->DeviceExists(Devices::JandyDeviceType{ Devices::JandyDeviceId{ FastTouchAddress::DirectHalf(candidate) } });
			});
		if (FastTouchAddress::CANDIDATES.end() == address)
		{
			return;
		}

		m_FastTouchPanel = *address;
		LogNotify(Channel::Equipment, std::format("The app adds an emulated AqualinkTouch at 0x{:02x} for faster commands", *address));

		const auto features = SelectedDirectFeatures();
		if (features.IsAnyOn())
		{
			const Devices::JandyDeviceId direct_id{ FastTouchAddress::DirectHalf(*address) };
			LogNotify(Channel::Equipment, std::format("The app adds an emulated iAqualink at {} (set points: {}, on/off commands: {}, change notices: {}, lights: {})", direct_id, features.setpoints, features.switching, features.change_notices, features.lights));
			m_EquipmentHub->AddDevice(std::make_unique<Devices::IAQDirectDevice>(std::make_shared<Devices::JandyDeviceType>(direct_id), m_HubLocator, features));
		}

		m_EquipmentHub->AddDevice(std::make_unique<Devices::IAQDevice>(std::make_shared<Devices::JandyDeviceType>(Devices::JandyDeviceId{ *address }), m_HubLocator, true));
	}

	const std::vector<JandyEquipment::EmulatedDevice>& JandyEquipment::EmulatedDevices()
	{
		// Auto-startup and this class can add a device at any time.
		if (const auto count = m_EquipmentHub->DeviceCount(); count != m_ExaminedDeviceCount)
		{
			m_EmulatedDevices.clear();
			m_EquipmentHub->ForEachDevice([this](Interfaces::IDevice& device)
				{
					if (auto* emulated = dynamic_cast<Devices::Capabilities::Emulated*>(&device); nullptr != emulated)
					{
						m_EmulatedDevices.push_back({ .device = &device, .emulated = emulated });
					}
				});
			m_ExaminedDeviceCount = count;
		}
		return m_EmulatedDevices;
	}

	void JandyEquipment::WatchForLateReplies(const Messages::JandyMessage& message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("JandyEquipment::WatchForLateReplies", std::source_location::current());

		using Devices::Capabilities::ReplyLimit;

		bool is_emulating{ false };
		bool is_our_address{ false };
		for (const auto& [device, emulated] : EmulatedDevices())
		{
			if (emulated->IsEmulated())
			{
				is_emulating = true;
				is_our_address = is_our_address || (device->DeviceId() == message.Destination());
			}
		}

		if (!is_emulating)
		{
			return;
		}

		const auto now = LateReplyGuard::Clock::now();
		if (const auto pause = m_LateReplyGuard.OnMessage(message.Destination(), message.Id(), is_our_address, now); pause.has_value())
		{
			LogWarning(Channel::Equipment, std::format("The app sends {} for {} seconds, because its replies possibly reach the panel too late: {}. A late reply can operate equipment. Check the serial link",
				(ReplyLimit::Silent == pause->limit) ? "nothing" : "no commands", pause->duration.count(), pause->reason));
			m_DataHub->RepliesPausedFor = pause->duration;
		}

		const auto limit = m_LateReplyGuard.Limit(now);
		if ((ReplyLimit::None == limit) && m_DataHub->RepliesPausedFor.has_value())
		{
			LogNotify(Channel::Equipment, "The app sends replies and commands again");
			m_DataHub->RepliesPausedFor.reset();
		}

		// Do this on each message, because auto-startup can add an emulated device later.
		for (const auto& [device, emulated] : EmulatedDevices())
		{
			if (emulated->CurrentReplyLimit() != limit)
			{
				emulated->LimitReplies(limit);
			}
		}
	}

	void JandyEquipment::HoldReplyIfLate(const Messages::JandyMessage& message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("JandyEquipment::HoldReplyIfLate", std::source_location::current());

		// Only on a network link: a USB adapter holds nothing back, and a replayed recording does
		// not have the speed of the bus.
		if (!m_DataHub->IsNetworkLink)
		{
			return;
		}

		const auto* received = dynamic_cast<const Interfaces::IMessageSignalRecvBase*>(&message);
		if ((nullptr == received) || !received->Arrival().has_value())
		{
			return;
		}

		// The panel asks for the number that belongs to a key of ours. If there is no answer, it takes
		// the number as 0. It pauses before it asks, and then waits for approximately 1 s.
		const bool must_answer = (Messages::JandyMessageIds::IAQ_ControlReady == message.Id());

		const auto delay = m_LateArrivalDetector.OnMessage(message.Destination().Id()(), received->Arrival().value());

		for (const auto& [device, emulated] : EmulatedDevices())
		{
			emulated->HoldReply(delay.has_value() && !must_answer && emulated->IsEmulated());
			if (delay.has_value() && !must_answer && emulated->IsEmulationActive() && (device->DeviceId() == message.Destination()))
			{
				LogInfo(Channel::Equipment, std::format("No reply to a message for {}, because the serial link held it back: {}", message.Destination().Id(), delay.value()));
			}
		}
	}

	void JandyEquipment::IdentifyAndAddDevice(const Messages::JandyMessage& message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("JandyEquipment::IdentifyAndAddDevice", std::source_location::current());

		HoldReplyIfLate(message);
		WatchForLateReplies(message);
		DetectRealIAqualink(message);
		DetectPowerCenters(message);
		ReportPanelFeatures();
		AddExtraPanels(message);

		if (Messages::JandyMessageIds::Probe == message.Id() || m_EquipmentHub->DeviceExists(message.Destination()))
		{
			// A probe message is just the Aqualink master looking for a (potentially non-existant) device,
			// or we already have this device in the devices list...do nothing.
		}
		else if (CanAddExtraPanels() && m_FastTouchAddress.IsSilent(message.Destination().Id()()))
		{
			// Possibly the panel that the app emulated before a restart. If a real panel answers, the
			// next message adds it.
		}
		else
		{
			auto device_id = std::make_unique<Devices::JandyDeviceType>(message.Destination().Id());

			switch (message.Destination().Class())
			{
			case Devices::DeviceClasses::IAQ:
				LogInfo(Channel::Equipment, std::format("Adding new IAQ device with id: {}", message.Destination().Id()));
				m_EquipmentHub->AddDevice(std::make_unique<Devices::IAQDevice>(std::move(device_id), m_HubLocator, false));
				break;

			case Devices::DeviceClasses::AqualinkTouch:
				// Passively snoop a real iAqualink2's UI half (AqualinkTouch, 0x30-0x33).
				// The rich status (MainStatus/AuxStatus/pages) is sent to this address,
				// whereas the 0xA0-0xA3 IAQ side only carries the heartbeat. Created
				// NON-emulated, so it never transmits (ACKs are gated by IsEmulated in
				// emulated.h) -- it only decodes the stream into the DataHub. This lets us
				// "use" a real iAqualink2 by watching what it does, without bus contention.
				LogInfo(Channel::Equipment, std::format("Adding new AqualinkTouch (iAqualink2 UI) device with id: {}", message.Destination().Id()));
				m_EquipmentHub->AddDevice(std::make_unique<Devices::IAQDevice>(std::move(device_id), m_HubLocator, false));
				break;

			case Devices::DeviceClasses::OneTouch:
				LogInfo(Channel::Equipment, std::format("Adding new OneTouch device with id: {}", message.Destination().Id()));
				m_EquipmentHub->AddDevice(std::make_unique<Devices::OneTouchDevice>(std::move(device_id), m_HubLocator, false));
				break;

			case Devices::DeviceClasses::PDA:
				LogInfo(Channel::Equipment, std::format("Adding new PDA device with id: {}", message.Destination().Id()));
				m_EquipmentHub->AddDevice(std::make_unique<Devices::PDADevice>(std::move(device_id), m_HubLocator, false));
				break;

			case Devices::DeviceClasses::RS_Keypad:
				LogInfo(Channel::Equipment, std::format("Adding new RS Keypad device with id: {}", message.Destination().Id()));
				m_EquipmentHub->AddDevice(std::make_unique<Devices::KeypadDevice>(std::move(device_id), m_HubLocator, false));
				break;

			case Devices::DeviceClasses::DualSpaSwitch:
			case Devices::DeviceClasses::SpaRemote:
				// Spaside remotes ("Dual Spa Switch" = 2x4rem at 0x10-0x13, "Spa Link" = 8button
				// at 0x20-0x23) are spa-side keypads. SpasideRemoteDevice decodes their button
				// presses by correlating the master's poll (a cmd-0x02 Status to our id) with the
				// generic Ack the remote sends back to the master (see spaside_remote_device.h).
				// Created non-emulated: passively observe a real remote on the bus.
				LogInfo(Channel::Equipment, [&message] { return std::format("Adding new {} (spaside remote) device with id: {}", magic_enum::enum_name(message.Destination().Class()), message.Destination().Id()); });
				m_EquipmentHub->AddDevice(std::make_unique<Devices::SpasideRemoteDevice>(std::move(device_id), m_HubLocator, false));
				break;

			case Devices::DeviceClasses::SerialAdapter:
				LogInfo(Channel::Equipment, std::format("Adding new Serial Adapter device with id: {}", message.Destination().Id()));
				m_EquipmentHub->AddDevice(std::make_unique<Devices::SerialAdapterDevice>(std::move(device_id), m_HubLocator, false));
				break;

			case Devices::DeviceClasses::LX_Heater:
			case Devices::DeviceClasses::JXi_Heater:
			case Devices::DeviceClasses::HeatPump:
				// All three heater classes map to the same HeaterDevice; the wire
				// class is preserved in the device id so they remain distinguishable.
				LogInfo(Channel::Equipment, [&message] { return std::format("Adding new {} device with id: {}", magic_enum::enum_name(message.Destination().Class()), message.Destination().Id()); });
				m_EquipmentHub->AddDevice(std::make_unique<Devices::HeaterDevice>(std::move(device_id), m_HubLocator));
				break;

			case Devices::DeviceClasses::SWG_Aquarite:
				LogInfo(Channel::Equipment, std::format("Adding new SWG device with id: {}", message.Destination().Id()));
				m_EquipmentHub->AddDevice(std::make_unique<Devices::AquariteDevice>(std::move(device_id), m_HubLocator));
				break;

			case Devices::DeviceClasses::Jandy_ePump:
			case Devices::DeviceClasses::Jandy_ePump_Ext:
				LogInfo(Channel::Equipment, std::format("Adding new ePump device with id: {}", message.Destination().Id()));
				m_EquipmentHub->AddDevice(std::make_unique<Devices::EPumpDevice>(std::move(device_id), m_HubLocator));
				break;

			case Devices::DeviceClasses::Chemlink:
				LogInfo(Channel::Equipment, std::format("Adding new Chemlink device with id: {}", message.Destination().Id()));
				m_EquipmentHub->AddDevice(std::make_unique<Devices::ChemlinkDevice>(std::move(device_id), m_HubLocator, /*request_seen=*/true));
				break;

			case Devices::DeviceClasses::RemotePowerCenter:
				LogInfo(Channel::Equipment, [&message] { return std::format("Adding new remote power center device with id: {}", message.Destination().Id()); });
				m_EquipmentHub->AddDevice(std::make_unique<Devices::RemotePowerCenterDevice>(std::move(device_id), m_HubLocator));
				break;

			case Devices::DeviceClasses::LaminarController:
				LogInfo(Channel::Equipment, [&message] { return std::format("Adding new laminar controller device with id: {}", message.Destination().Id()); });
				m_EquipmentHub->AddDevice(std::make_unique<Devices::LaminarControllerDevice>(std::move(device_id), m_HubLocator));
				break;

			case Devices::DeviceClasses::Jandy_Light:
				LogInfo(Channel::Equipment, std::format("Adding new Jandy Light device with id: {}", message.Destination().Id()));
				{
					std::optional<Auxillaries::JandyAuxillaryIds> relay;
					if (const auto it = std::ranges::find(m_LightRelays, message.Destination().Id()(), [](const auto& mapping) { return mapping.Light(); }); m_LightRelays.end() != it)
					{
						relay = it->Relay;
					}
					m_EquipmentHub->AddDevice(std::make_unique<Devices::LightsDevice>(std::move(device_id), m_HubLocator, relay));
				}
				break;

			default:
				if (m_DecodeToMaster && (Devices::DeviceClasses::AqualinkMaster == message.Destination().Class()))
				{
					// --decode-to-master: observe-only decode of frames addressed TO the master (0x00).
					// Never transmits / emulates / replays -- it only surfaces the decode for analysis.
					LogInfo(Channel::Messages, [this, &message] { return FormatToMasterTraffic(message); });
				}
				else if (Devices::DeviceClasses::AqualinkMaster == message.Destination().Class())
				{
					// A reply from a device to the panel. The panel is not a device to add, so there is nothing to report.
				}
				else if (const auto device_class = message.Destination().Class(); m_ReportedUnsupportedClasses.insert(device_class).second)
				{
					// First time this class is seen as unsupported: surface it once at
					// Notify so an operator sees the gap, then stay silent for every
					// subsequent message addressed to the same class (rate limiting --
					// previously this logged a Debug line on every such message).
					LogNotify(Channel::Equipment, [&device_class, &message] { return std::format("Device class ({}, {}) not supported.", magic_enum::enum_name(device_class), message.Destination().Id()); });
				}
				break;
			}
		}

		// Capture statistics, given we are processing every message.  Resolve the
		// per-id counter once (a single map lookup) and reuse it for both the
		// increment and the trace, instead of indexing MessageCounts twice.
		const auto message_id = message.Id();
		auto& message_counter = m_StatsHub->MessageCounts[message_id];
		++message_counter;

		LogTrace(Channel::Equipment, [&message_counter, &message_id] { return std::format("Stats: {} messages of type {} received", message_counter, magic_enum::enum_name(message_id)); });
	}

	void JandyEquipment::DisplayUnknownMessages(const Messages::JandyMessage& message) const
	{
		LogDebug(
			Channel::Equipment,
			std::format(
				"Unknown message received -> cannot process: destination {} ({}), message id {} (0x{:02x}), length {} bytes, checksum 0x{:02x}",
				magic_enum::enum_name(message.Destination().Class()),
				message.Destination().Id(),
				magic_enum::enum_name(message.Id()),
				message.RawId(),
				message.MessageLength(),
				message.ChecksumValue()
			)
		);
	}

}
// namespace AqualinkAutomate::Equipment
