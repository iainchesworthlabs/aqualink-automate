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
#include "devices/capabilities/emulated.h"
#include "devices/iaq_direct_device.h"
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

	class JandyEquipment : public Interfaces::IEquipment, public Interfaces::IStatusPublisher
	{
	public:
		explicit JandyEquipment(Kernel::HubLocator& hub_locator, bool decode_to_master = false, std::vector<Devices::JandyLightRelay> light_relays = {});
		~JandyEquipment() override;

	private:
		void IdentifyAndAddDevice(const Messages::JandyMessage& message);

		// One iAqualink at a time: count the exchanges that a REAL iAqualink completes (a poll
		// or a heartbeat from the master, then an ACK), and stop our emulated one if there is
		// a real one at a different address.
		void DetectRealIAqualink(const Messages::JandyMessage& message);

		// The controller also asks for remote power centers that it does not have. Only one that
		// answers is there.
		void DetectPowerCenters(const Messages::JandyMessage& message);
		void SuppressEmulatedIAqualinks();

		// The panel sends each status page to only one iAqualink, so do not take them from the real one:
		// stop the extra panels, or the part of them that the person did not turn on.
		bool KeepFastTouchPanel() const;
		void LimitExtraPanels() const;
		void OnRealIAqualinkFound() const;

		// Add the extra panels, once the panel's revision is known to permit them and an address
		// is known to be free.
		void AddExtraPanels(const Messages::JandyMessage& message);
		bool CanAddExtraPanels() const;
		Devices::DirectPanelFeatures SelectedDirectFeatures() const;

		// Tell the person one time which features the revision of the panel turns on.
		void ReportPanelFeatures();
		bool IsEmulatedIAqualink(const Interfaces::IDeviceIdentifier& device_id);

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

		// The devices that can emulate. The checks below need them for each message, and a
		// dynamic_cast of each device for each message is slow.
		struct EmulatedDevice
		{
			Interfaces::IDevice* device;
			Devices::Capabilities::Emulated* emulated;
		};
		const std::vector<EmulatedDevice>& EmulatedDevices();

		// Stops our replies for a time if they reach the bus too late (see LateReplyGuard).
		void WatchForLateReplies(const Messages::JandyMessage& message);

		// Do not answer a message that reached the app too late (see LateArrivalDetector).
		void HoldReplyIfLate(const Messages::JandyMessage& message);

		std::vector<boost::signals2::connection> m_MessageConnections;

		std::vector<EmulatedDevice> m_EmulatedDevices{};
		std::size_t m_ExaminedDeviceCount{ 0 };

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
		std::optional<std::uint8_t> m_AwaitingIAqualinkAckFrom{};
		std::unordered_map<std::uint8_t, std::uint8_t> m_IAqualinkExchanges{};

		// Remote power centers: as for a real iAqualink, a number of consecutive exchanges is proof.
		static constexpr std::uint8_t POWER_CENTER_EXCHANGES{ 5 };
		std::optional<std::uint8_t> m_AwaitingPowerCenter{};
		std::unordered_map<std::uint8_t, std::uint8_t> m_PowerCenterExchanges{};

		LateReplyGuard m_LateReplyGuard{};
		LateArrivalDetector m_LateArrivalDetector{};

		FastTouchAddress m_FastTouchAddress{};
		std::string m_ReportedRevision{};
		bool m_ReportedWithRealIAqualink{ false };
		std::optional<std::uint8_t> m_FastTouchPanel{};   // its address, once added

		// --jandy-light-aux-map: the aux relay that switches each colour-light controller.
		std::vector<Devices::JandyLightRelay> m_LightRelays;
	};

}
// namespace AqualinkAutomate::Equipment
