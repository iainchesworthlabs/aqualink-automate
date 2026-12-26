#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <boost/signals2.hpp>

#include "interfaces/iequipment.h"
#include "interfaces/istatuspublisher.h"
#include "devices/jandy_device.h"
#include "devices/jandy_device_id.h"
#include "devices/jandy_device_types.h"
#include "equipment/fast_touch_address.h"
#include "equipment/late_arrival_detector.h"
#include "equipment/late_reply_guard.h"
#include "generator/jandy_message_generator.h"
#include "messages/jandy_message.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"
#include "kernel/hub_locator.h"
#include "kernel/statistics_hub.h"
#include "options/validators/jandy_light_relay_validator.h"
#include "protocol/protocol_handler.h"

namespace AqualinkAutomate::Equipment
{

	// Emulated iAqualink panels beside a real one. All are off unless the person turns them on.
	struct ExtraPanels
	{
		bool fast_touch{ false };         // a page panel at a free 0x30-0x32 address
		bool direct_setpoints{ false };   // its 0xA0-0xA2 half, for one-message set points
		bool direct_switching{ false };   // the same half, for on/off commands
		bool change_notices{ false };     // the same half, to hear of each change
	};

	class JandyEquipment : public Interfaces::IEquipment, public Interfaces::IStatusPublisher
	{
	public:
		explicit JandyEquipment(Kernel::HubLocator& hub_locator, bool decode_to_master = false, std::vector<Devices::JandyLightRelay> light_relays = {}, ExtraPanels extra_panels = {});
		~JandyEquipment() override;

	private:
		void IdentifyAndAddDevice(const Messages::JandyMessage& message);

		// One iAqualink at a time: count the exchanges that a REAL iAqualink completes (a poll
		// or a heartbeat from the master, then an ACK), and stop our emulated one if there is
		// a real one at a different address.
		void DetectRealIAqualink(const Messages::JandyMessage& message);
		void SuppressEmulatedIAqualinks() const;

		// Add the extra panels, once the panel's revision is known to permit them and an address
		// is known to be free.
		void AddExtraPanels(const Messages::JandyMessage& message);
		bool IsEmulatedIAqualink(const Interfaces::IDeviceIdentifier& device_id) const;

		// Connect IdentifyAndAddDevice as a slot of every supplied message type's
		// static signal in one fold expression, replacing the 38 byte-identical
		// push_back(...->GetSignal()->connect(std::bind(...))) lines.  Each MSGS
		// exposes a static GetSignal() (CRTP IMessageSignalRecv<MSGS>); the slot
		// receives a 'const MSGS&' which binds to the 'const JandyMessage&'
		// parameter via the public base.
		template <typename... MSGS>
		void ConnectIdentify()
		{
			(m_MessageConnections.push_back(
				MSGS::GetSignal()->connect(
					[this](const Messages::JandyMessage& message) { IdentifyAndAddDevice(message); })),
				...);
		}

		void DisplayUnknownMessages(const Messages::JandyMessage& message) const;

		// Stops our replies for a time if they reach the bus too late (see LateReplyGuard).
		void WatchForLateReplies(const Messages::JandyMessage& message);

		// Do not answer a message that reached the app too late (see LateArrivalDetector).
		void HoldReplyIfLate(const Messages::JandyMessage& message);

		std::vector<boost::signals2::connection> m_MessageConnections;

		// Device classes already reported as unsupported, so the per-message
		// dispatch emits a single Notify per distinct class instead of a Debug
		// line on every message addressed to an unsupported class (rate limiting).
		std::unordered_set<Devices::DeviceClasses> m_ReportedUnsupportedClasses;

		Kernel::HubLocator& m_HubLocator;
		std::shared_ptr<Kernel::DataHub> m_DataHub{ nullptr };
		// Raw (non-owning) pointer, NOT a shared_ptr: the EquipmentHub OWNS this
		// JandyEquipment (held by unique_ptr in the hub), so a shared_ptr back to
		// the hub forms a reference cycle that leaks the hub + all equipment and
		// devices at shutdown, and leaves this object's static message-signal
		// slots connected with a dangling HubLocator reference (use-after-free on
		// a later emission). The hub always outlives the equipment.
		Kernel::EquipmentHub* m_EquipmentHub{ nullptr };
		std::shared_ptr<Kernel::StatisticsHub> m_StatsHub{ nullptr };

		// --decode-to-master diagnostic: when true, frames addressed to the master (0x00)
		// are decoded and logged (observe-only). Off in normal operation.
		bool m_DecodeToMaster{ false };

		// Real iAqualink detection. More than one exchange is necessary, because a reply from
		// some other device can arrive late, in the slot of an address where there is no device.
		// They must be consecutive at one address: late replies that are days apart are not proof.
		static constexpr std::uint8_t REAL_IAQUALINK_EXCHANGES{ 3 };
		bool m_RealIAqualinkFound{ false };
		std::optional<std::uint8_t> m_AwaitingIAqualinkAckFrom{};
		std::unordered_map<std::uint8_t, std::uint8_t> m_IAqualinkExchanges{};

		LateReplyGuard m_LateReplyGuard{};
		LateArrivalDetector m_LateArrivalDetector{};

		ExtraPanels m_ExtraPanels{};
		FastTouchAddress m_FastTouchAddress{};
		std::optional<std::uint8_t> m_FastTouchPanel{};   // its address, once added

		// --jandy-light-aux-map: the aux relay that switches each colour-light controller.
		std::vector<Devices::JandyLightRelay> m_LightRelays;
	};

}
// namespace AqualinkAutomate::Equipment
