#include <chrono>
#include <cstddef>
#include <format>
#include <utility>

#include <nlohmann/json.hpp>

#include "devices/jandy_device_types.h"
#include "logging/logging.h"
#include "messages/chemlink/chemlink_message_settings.h"
#include "messages/jandy_message_ids.h"
#include "messages/jandy_message_text_helpers.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	namespace
	{
		constexpr uint16_t ORP_SCALE{ 10 };

		Kernel::ChemicalFeeders ToFeeder(uint8_t value)
		{
			switch (value)
			{
			case 0x00: return Kernel::ChemicalFeeders::None;
			case 0x01: return Kernel::ChemicalFeeders::Granular;
			case 0x02: return Kernel::ChemicalFeeders::Liquid;
			case 0x03: return Kernel::ChemicalFeeders::ErosionHighPressure;
			case 0x04: return Kernel::ChemicalFeeders::MBV;
			case 0x05: return Kernel::ChemicalFeeders::ErosionLowPressure;
			case 0x06: return Kernel::ChemicalFeeders::Salt;
			default:   return Kernel::ChemicalFeeders::Unknown;
			}
		}

		Kernel::PhChemicals ToChemical(uint8_t value)
		{
			switch (value)
			{
			case 0x00: return Kernel::PhChemicals::Acid;
			case 0x01: return Kernel::PhChemicals::Base;
			default:   return Kernel::PhChemicals::Unknown;
			}
		}

		// The controller sends a code for the time.
		std::optional<Kernel::FeedTime> ToFeedTime(uint8_t code)
		{
			using namespace std::chrono_literals;

			switch (code)
			{
			case 0x00: return Kernel::FeedTime{ .Duration = 500ms };
			case 0x01: return Kernel::FeedTime{ .Duration = 1s };
			case 0x02: return Kernel::FeedTime{ .Duration = 2s };
			case 0x03: return Kernel::FeedTime{ .Duration = 3s };
			case 0x04: return Kernel::FeedTime{ .Duration = 4s };
			case 0x05: return Kernel::FeedTime{ .Duration = 5s };
			case 0x06: return Kernel::FeedTime{ .Duration = 10s };
			case 0x07: return Kernel::FeedTime{ .Duration = 15s };
			case 0x08: return Kernel::FeedTime{ .Duration = 20s };
			case 0x09: return Kernel::FeedTime{ .Duration = 30s };
			case 0x0A: return Kernel::FeedTime{ .Duration = 1min };
			case 0x0B: return Kernel::FeedTime{ .Duration = 2min };
			case 0x0C: return Kernel::FeedTime{ .Duration = 3min };
			case 0x0D: return Kernel::FeedTime{ .Duration = 4min };
			case 0x0E: return Kernel::FeedTime{ .Duration = 5min };
			case 0x0F: return Kernel::FeedTime{ .Duration = 10min };
			case 0x10: return Kernel::FeedTime{ .Duration = 15min };
			case 0x11: return Kernel::FeedTime{ .IsContinuous = true };
			default:   return std::nullopt;
			}
		}

		std::optional<Kernel::MonthAndDay> ToDate(std::span<const uint8_t> settings, uint8_t offset)
		{
			const Kernel::MonthAndDay date{ .Month = settings[offset], .Day = settings[offset + 1U] };
			if ((date.Month < 1) || (date.Month > 12) || (date.Day < 1) || (date.Day > 31))
			{
				return std::nullopt;
			}
			return date;
		}
	}
	// unnamed namespace

	ChemlinkMessage_Settings::ChemlinkMessage_Settings() noexcept :
		ChemlinkMessage(JandyMessageIds::Chemlink_Settings),
		Interfaces::IMessageSignalRecv<ChemlinkMessage_Settings>()
	{
	}

	bool ChemlinkMessage_Settings::IsWrite(JandyMessageIds id, uint8_t destination)
	{
		return (Devices::DeviceClasses::Chemlink == Devices::JandyDeviceType(destination).Class())
			&& ((JandyMessageIds::Message == id) || (JandyMessageIds::MessageLong == id));
	}

	const std::optional<Kernel::OrpControlSettings>& ChemlinkMessage_Settings::Orp() const
	{
		return m_Orp;
	}

	const std::optional<Kernel::PhControlSettings>& ChemlinkMessage_Settings::Ph() const
	{
		return m_Ph;
	}

	std::string ChemlinkMessage_Settings::ToString() const
	{
		return std::format("Packet: {} || Payload: Settings: {}", ChemlinkMessage::ToString(), nlohmann::json(Kernel::ChemistryControllerSettings{ .Orp = m_Orp, .Ph = m_Ph }).dump());
	}

	bool ChemlinkMessage_Settings::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		return false;
	}

	bool ChemlinkMessage_Settings::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&message_bytes]() { return std::format("Deserialising {} bytes from span into ChemlinkMessage_Settings type", message_bytes.size()); });

		m_Orp.reset();
		m_Ph.reset();

		if (!Text::RequireIndex(message_bytes, Index_Command, "ChemlinkMessage_Settings", "Command"))
		{
			return false;
		}

		const auto message_type = message_bytes[JandyMessage::Index_MessageType];
		const bool is_reply = (std::to_underlying(JandyMessageIds::Chemlink_Settings) == message_type);
		const bool is_orp = is_reply ? (COMMAND_ORP_SETTINGS == message_bytes[Index_Command]) : (std::to_underlying(JandyMessageIds::Message) == message_type);
		const bool is_ph = is_reply ? (COMMAND_PH_SETTINGS == message_bytes[Index_Command]) : (std::to_underlying(JandyMessageIds::MessageLong) == message_type);

		// A reply has the command before the settings.
		const std::size_t first_setting = is_reply ? (Index_Command + 1U) : Index_Command;
		if (message_bytes.size() < first_setting + JandyMessage::PACKET_FOOTER_LENGTH)
		{
			return true;
		}
		const auto settings = message_bytes.subspan(first_setting, message_bytes.size() - first_setting - JandyMessage::PACKET_FOOTER_LENGTH);

		if (is_orp && (settings.size() > Offset_Orp_NextCleaning + 1U))
		{
			m_Orp = Kernel::OrpControlSettings{
				.SetpointMillivolts = static_cast<uint16_t>(settings[Offset_Setpoint] * ORP_SCALE),
				.HighAlertMillivolts = static_cast<uint16_t>(settings[Offset_HighAlert] * ORP_SCALE),
				.LowAlertMillivolts = static_cast<uint16_t>(settings[Offset_LowAlert] * ORP_SCALE),
				.Feeder = ToFeeder(settings[Offset_Feeder]),
				.Feed = ToFeedTime(settings[Offset_FeedTime]),
				.DelayMinutes = settings[Offset_Delay],
				.WaitForPh = (0 != settings[Offset_Orp_WaitForPh]),
				.StopPh = (0 != settings[Offset_Orp_StopPh]),
				.NextCleaning = ToDate(settings, Offset_Orp_NextCleaning)
			};
		}
		else if (is_ph && (settings.size() > Offset_Ph_NextCalibration + 1U))
		{
			m_Ph = Kernel::PhControlSettings{
				.SetpointTenths = settings[Offset_Setpoint],
				.HighAlertTenths = settings[Offset_HighAlert],
				.LowAlertTenths = settings[Offset_LowAlert],
				.Feeder = ToFeeder(settings[Offset_Feeder]),
				.Chemical = ToChemical(settings[Offset_Ph_Chemical]),
				.Feed = ToFeedTime(settings[Offset_FeedTime]),
				.DelayMinutes = settings[Offset_Delay],
				.NextCleaning = ToDate(settings, Offset_Ph_NextCleaning),
				.NextCalibration = ToDate(settings, Offset_Ph_NextCalibration)
			};
		}

		return true;
	}

}
// namespace AqualinkAutomate::Messages
