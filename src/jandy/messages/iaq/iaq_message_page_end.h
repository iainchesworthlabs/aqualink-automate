#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "messages/iaq/iaq_message.h"

namespace AqualinkAutomate::Messages
{

	// IAQ_PageEnd (0x28) closes a page and has the date and time of the panel in its payload:
	// month, day, year (from 2000), hour (24-hour clock), minute. The panel sends it for each page,
	// and one time each minute.
	class IAQMessage_PageEnd : public IAQMessage, public Interfaces::IMessageSignalRecv<IAQMessage_PageEnd>
	{
	public:
		static constexpr uint8_t Index_Month = 4;
		static constexpr uint8_t Index_Day = 5;
		static constexpr uint8_t Index_Year = 6;
		static constexpr uint8_t Index_Hour = 7;
		static constexpr uint8_t Index_Minute = 8;

	public:
		IAQMessage_PageEnd() noexcept;
		~IAQMessage_PageEnd() override = default;

		// Empty when the payload has no valid date and time.
		const std::optional<std::chrono::local_time<std::chrono::minutes>>& PanelTime() const;

		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		std::optional<std::chrono::local_time<std::chrono::minutes>> m_PanelTime;
	};

}
// namespace AqualinkAutomate::Messages
