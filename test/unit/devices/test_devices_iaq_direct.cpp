#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <boost/signals2.hpp>
#include <boost/test/unit_test.hpp>

#include "jandy/devices/iaq_direct_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/serial_adapter_device.h"
#include "jandy/messages/iaq/iaq_message_control_data_response.h"
#include "jandy/messages/jandy_message_ack.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"
#include "kernel/temperature.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using Capabilities::ActuationResult;

namespace
{
	constexpr uint8_t ADDRESS{ 0xA0 };
	constexpr uint8_t PROBE{ 0x00 };
	constexpr uint8_t HEARTBEAT{ 0x53 };
	constexpr uint8_t COMMAND_READY{ 0x73 };

	using Bytes = std::vector<uint8_t>;

	struct DirectPanelFixture
	{
		DirectPanelFixture() :
			device(std::make_shared<JandyDeviceType>(JandyDeviceId(ADDRESS)), harness.HubLocatorRef()),
			acks(Messages::JandyMessage_Ack::GetPublisher()->connect([this](std::reference_wrapper<const Messages::JandyMessage_Ack> message) { Record(message.get()); })),
			long_messages(Messages::IAQMessage_ControlDataResponse::GetPublisher()->connect([this](std::reference_wrapper<const Messages::IAQMessage_ControlDataResponse> message) { Record(message.get()); }))
		{
			harness.DataHub()->SystemTemperatureUnits(Kernel::TemperatureUnits::Celsius);
		}

		template<typename MESSAGE>
		void Record(const MESSAGE& message)
		{
			reply.clear();
			message.SerializeContents(reply);
		}

		// Send one message to the device, and get the contents of its reply.
		Bytes Send(uint8_t command, const Bytes& payload = {})
		{
			reply.clear();
			harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(ADDRESS, command, payload));
			return reply;
		}

		void Connect()
		{
			for (int i = 0; i < 3; ++i) { Send(HEARTBEAT); }
		}

		Test::MockReplayHarness harness;
		IAQDirectDevice device;
		Bytes reply;
		boost::signals2::scoped_connection acks;
		boost::signals2::scoped_connection long_messages;
	};
}

BOOST_FIXTURE_TEST_SUITE(IAQDirectDevice_TestSuite, DirectPanelFixture)

// The replies of the real module on a REV T panel (powercycle_1.cap).
BOOST_AUTO_TEST_CASE(StartUp_GetsTheRepliesOfARealModule)
{
	BOOST_CHECK((Bytes{ 0x00, 0x00 } == Send(PROBE)));
	BOOST_CHECK((Bytes{ 0x61, 0x00 } == Send(0x61, { 0x00, 0x00, 0x00, 0x01, 0x00, 0x1D })));
	BOOST_CHECK((Bytes{ 0x50, 0x00 } == Send(0x50, { 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00 })));
	BOOST_CHECK((Bytes{ 0x51, 0x00 } == Send(0x51, { '1', 'B', 'A', '6', '2', '8', '2', '5', 'B', '7', 'C', '6', '9', 'A', '4', 'C', 0x00 })));
	BOOST_CHECK((Bytes{ 0x59, 0x00 } == Send(0x59, { 0x01 })));
	BOOST_CHECK((Bytes{ 0x52, 0x00 } == Send(0x52, { 0x03 })));
	BOOST_CHECK((Bytes{ 0x1F, 0x00 } == Send(HEARTBEAT)));

	const auto answer = Send(0x58);
	BOOST_REQUIRE_EQUAL(answer.size(), 17u);
	BOOST_CHECK_EQUAL(answer[0], 0x58);
}

BOOST_AUTO_TEST_CASE(NoCommand_BeforeThePanelKeepsContact)
{
	BOOST_CHECK(ActuationResult::NotSupported == device.SetPoolSetpoint(28));
	Connect();
	BOOST_CHECK(ActuationResult::Accepted == device.SetPoolSetpoint(28));
	BOOST_CHECK(ActuationResult::Busy == device.SetSpaSetpoint(38));
}

BOOST_AUTO_TEST_CASE(SetPoint_IsSentInOneMessage_AndConfirmed)
{
	Connect();
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetSpaSetpoint(38));

	BOOST_CHECK((Bytes{ 0x3F, 0x20 } == Send(HEARTBEAT)));

	Bytes expected(17, 0x00);
	expected[0] = 0x73;
	expected[1] = 0x01;
	expected[2] = 0x06;
	expected[4] = 38;
	const auto sent = Send(COMMAND_READY);
	BOOST_CHECK_EQUAL_COLLECTIONS(sent.begin(), sent.end(), expected.begin(), expected.end());

	// It asks for the status, and the panel reports the new value.
	BOOST_CHECK((Bytes{ 0x1F, 0x08 } == Send(HEARTBEAT)));
	harness.DataHub()->SpaTempSetpoint(Kernel::Temperature::ConvertToTemperatureInCelsius(38));
	Send(HEARTBEAT);

	BOOST_CHECK(!device.IsRefusedByPanel());
	BOOST_CHECK(ActuationResult::Accepted == device.SetPoolSetpoint(28));
	Send(HEARTBEAT);
	BOOST_CHECK_EQUAL(Send(COMMAND_READY).at(2), 0x05);
}

BOOST_AUTO_TEST_CASE(ACommandThatThePanelIgnores_GoesToTheNextController)
{
	auto owned = std::make_unique<SerialAdapterDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(0x48)), harness.HubLocatorRef(), true);
	const auto* adapter = owned.get();
	harness.HubLocatorRef().Find<Kernel::EquipmentHub>()->AddDevice(std::move(owned));

	Connect();
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetPoolSetpoint(28));
	Send(HEARTBEAT);
	Send(COMMAND_READY);
	BOOST_CHECK(!adapter->DescribeDiagnostics()["has_pending_command"].get<bool>());

	for (int i = 0; i < 10; ++i) { Send(HEARTBEAT); }

	BOOST_CHECK(device.IsRefusedByPanel());
	BOOST_CHECK(adapter->DescribeDiagnostics()["has_pending_command"].get<bool>());
	BOOST_CHECK(ActuationResult::NotSupported == device.SetPoolSetpoint(28));
}

BOOST_AUTO_TEST_CASE(ALimitOnReplies_CancelsTheCommand)
{
	Connect();
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetPoolSetpoint(28));
	Send(HEARTBEAT);

	device.LimitReplies(Capabilities::ReplyLimit::EmptyOnly);
	BOOST_CHECK((Bytes{ 0x73, 0x00 } == Send(COMMAND_READY)));
	BOOST_CHECK(ActuationResult::NotSupported == device.SetPoolSetpoint(28));

	device.LimitReplies(Capabilities::ReplyLimit::Silent);
	BOOST_CHECK(Send(HEARTBEAT).empty());
	BOOST_CHECK(Send(0x58).empty());
}

BOOST_AUTO_TEST_SUITE_END()
