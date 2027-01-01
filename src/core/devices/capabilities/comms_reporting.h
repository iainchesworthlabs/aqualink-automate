#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace AqualinkAutomate::Devices::Capabilities
{

	// Kinds of bus equipment whose silence is worth an alert.
	enum class CommsDeviceKind
	{
		Chlorinator,
		Heater,
		ChemistryController,
		Light,
		Pump,
		Controller
	};

	// Stable identifier, used as `kind` in the device_lost_comms alert params.
	std::string_view CommsDeviceKindKey(CommsDeviceKind kind);

	// Human-readable ENGLISH name, used in the alert detail text.
	std::string_view CommsDeviceKindName(CommsDeviceKind kind);

	// True for equipment that can lose power, and so go silent, when the filter
	// pump is off.
	bool MayBeSilentWithoutFilterPump(CommsDeviceKind kind);

	enum class CommsState
	{
		NeverHeard,   // no message from the device itself yet
		Active,       // the device is replying
		Lost          // the device replied before, then went silent
	};

	// Protocol-agnostic capability for a device that can report whether the physical
	// equipment behind it still replies.
	//
	// Only a message sent BY the equipment counts as a reply. The controller polls
	// addresses at which nothing is fitted, so a message sent TO an address does not
	// show that equipment is there. A device that has never replied stays NeverHeard
	// and is never reported as lost.
	class CommsReporting
	{
	public:
		CommsReporting(CommsDeviceKind kind, std::uint8_t bus_id);
		virtual ~CommsReporting() = default;

	public:
		CommsState Comms() const { return m_CommsState; }
		CommsDeviceKind CommsKind() const { return m_CommsKind; }

		// Bus address formatted as "0x50".
		std::string CommsBusId() const;

		// What the equipment reported last, as an object for the Diagnostics page. Only valid while
		// the equipment replies.
		virtual nlohmann::json DescribeReadings() const;

	protected:
		// Call for each message sent by the equipment.
		void ReportCommsActive();

		// Call when the device's watchdog expires.
		void ReportCommsLost();

	private:
		CommsDeviceKind m_CommsKind;
		std::uint8_t m_CommsBusId;
		CommsState m_CommsState{ CommsState::NeverHeard };
	};

}
// namespace AqualinkAutomate::Devices::Capabilities
