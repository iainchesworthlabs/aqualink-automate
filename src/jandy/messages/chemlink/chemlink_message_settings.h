#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "kernel/chemistry_controller_settings.h"
#include "messages/chemlink/chemlink_message.h"

namespace AqualinkAutomate::Messages
{

	// The settings of a ChemLink. It sends them (0x22) when the panel asks, which is only after the
	// ChemLink connects. When a person changes a setting, the panel sends all of them to the ChemLink
	// (0x03 for ORP, 0x04 for pH). ORP is in tens of mV, and pH in tenths:
	//
	//   00 22 20 / 80 03   <feeder> <feed time> <delay> <set point> <high> <low> <wait pH> <stop pH> <month> <day>
	//   00 22 01 / 80 04   <feeder> <feed time> <delay> <set point> <high> <low> <chemical> <month> <day> <month> <day> <offset>
	//
	// The dates are the next cleaning and, for pH, the next calibration. The meanings come from the
	// simulator (docs/alwin32/aquatemp-wtrmatic.md).
	class ChemlinkMessage_Settings : public ChemlinkMessage, public Interfaces::IMessageSignalRecv<ChemlinkMessage_Settings>
	{
	public:
		static const uint8_t Index_Command = 4;

		// From the first setting.
		static const uint8_t Offset_Feeder = 0;
		static const uint8_t Offset_FeedTime = 1;
		static const uint8_t Offset_Delay = 2;
		static const uint8_t Offset_Setpoint = 3;
		static const uint8_t Offset_HighAlert = 4;
		static const uint8_t Offset_LowAlert = 5;

		static const uint8_t Offset_Orp_WaitForPh = 6;
		static const uint8_t Offset_Orp_StopPh = 7;
		static const uint8_t Offset_Orp_NextCleaning = 8;

		static const uint8_t Offset_Ph_Chemical = 6;
		static const uint8_t Offset_Ph_NextCleaning = 7;
		static const uint8_t Offset_Ph_NextCalibration = 9;

		static const uint8_t COMMAND_PH_SETTINGS = 0x01;
		static const uint8_t COMMAND_ORP_SETTINGS = 0x20;

	public:
		ChemlinkMessage_Settings() noexcept;
		~ChemlinkMessage_Settings() override = default;

		// True if this is a message from the panel to a ChemLink that sets its settings. For other
		// devices, the same two message ids are text.
		static bool IsWrite(JandyMessageIds id, uint8_t destination);


		// At most one of these has a value.
		const std::optional<Kernel::OrpControlSettings>& Orp() const;
		const std::optional<Kernel::PhControlSettings>& Ph() const;

		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		std::optional<Kernel::OrpControlSettings> m_Orp;
		std::optional<Kernel::PhControlSettings> m_Ph;
	};

}
// namespace AqualinkAutomate::Messages
