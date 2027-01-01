#include <format>
#include <functional>
#include <source_location>

#include "devices/pentair_chlorinator_device.h"
#include "devices/pentair_device_id.h"
#include "devices/pentair_vsp_pump_device.h"
#include "equipment/equipment_status.h"
#include "equipment/pentair_equipment.h"
#include "messages/pentair_message_constants.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Pentair::Equipment
{

	PentairEquipment::PentairEquipment(Kernel::HubLocator& hub_locator) :
		IEquipment(),
		IStatusPublisher(AqualinkAutomate::Equipment::EquipmentStatus_Unknown{}),
		m_HubLocator(hub_locator)
	{
		m_DataHub = m_HubLocator.Find<Kernel::DataHub>();
		m_EquipmentHub = m_HubLocator.Find<Kernel::EquipmentHub>().get();
		m_StatsHub = m_HubLocator.Find<Kernel::StatisticsHub>();

		m_MessageConnections.push_back(
			Messages::PentairPumpMessage_Status::GetSignal()->connect(
				std::bind_front(&PentairEquipment::IdentifyAndAddPump, this)));

		m_MessageConnections.push_back(
			Messages::PentairChlorinatorMessage_Status::GetSignal()->connect(
				std::bind_front(&PentairEquipment::IdentifyAndAddChlorinator, this)));

		m_MessageConnections.push_back(
			Messages::PentairControllerMessage_Status::GetSignal()->connect(
				std::bind_front(&PentairEquipment::IdentifyAndAddController, this)));
	}

	PentairEquipment::~PentairEquipment()
	{
		for (const auto& connection : m_MessageConnections)
		{
			connection.disconnect();
		}
	}

	void PentairEquipment::CountMessage(Messages::PentairMessageIds message_id)
	{
		// The serial-comms-loss alert and the history heartbeat read these counts to
		// tell a live bus from a silent one, so an installation with only Pentair
		// equipment must count its messages too.
		if (m_StatsHub)
		{
			++m_StatsHub->MessageCounts[message_id];
		}
	}

	void PentairEquipment::IdentifyAndAddPump(const Messages::PentairPumpMessage_Status& message)
	{
		CountMessage(message.Id());

		// Status frames are broadcast by the pump, so FROM is the pump address.
		// VSP pumps occupy the 0x60-0x6F address block.
		IdentifyAndAdd<Devices::PentairVSPPumpDevice>(
			message.From(),
			"VSP pump device",
			[](uint8_t address) { return (Messages::PUMP_ADDRESS_BASE <= address) && (address <= Messages::PUMP_ADDRESS_LAST); });
	}

	void PentairEquipment::IdentifyAndAddChlorinator(const Messages::PentairChlorinatorMessage_Status& message)
	{
		CountMessage(message.Id());

		// The IntelliChlor SWG always reports from the dedicated chlorinator
		// address; reject any other FROM so a malformed/spoofed frame cannot spawn
		// a phantom chlorinator device.
		IdentifyAndAdd<Devices::PentairChlorinatorDevice>(
			message.From(),
			"IntelliChlor device",
			[](uint8_t address) { return address == Messages::CHLORINATOR_ADDRESS; });
	}

	void PentairEquipment::IdentifyAndAddController(const Messages::PentairControllerMessage_Status& message)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("PentairEquipment::IdentifyAndAddController", std::source_location::current());

		CountMessage(message.Id());

		// The controller (IntelliCenter / EasyTouch) broadcasts from the fixed
		// controller/master address; ignore any other FROM.
		if (Messages::CONTROLLER_ADDRESS != message.From())
		{
			return;
		}

		// CAPTURE-GATED: the field offsets in PentairControllerMessage_Status do not
		// match the published status layout (water temperature at DATA[14], air at
		// DATA[18]), so a PentairControllerDevice would publish wrong temperatures
		// and circulation state.  Report the controller once and create no device
		// until the layout is confirmed against a real recording.
		if (!m_ControllerSeen)
		{
			m_ControllerSeen = true;
			LogWarning(Channel::Equipment, "Pentair controller detected; its status is not decoded yet, so no readings are shown for it");
		}
	}

}
// namespace AqualinkAutomate::Pentair::Equipment
