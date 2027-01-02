#include <cstdint>
#include <memory>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"

#include "jandy/auxillaries/jandy_auxillary_id.h"
#include "jandy/auxillaries/jandy_auxillary_status.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/remote_power_center_device.h"
#include "jandy/factories/jandy_auxillary_factory.h"
#include "jandy/messages/jandy_message_ids.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using Auxillaries::JandyAuxillaryIds;

namespace
{
	struct PowerCenterFixture
	{
		Test::MockReplayHarness Harness;

		RemotePowerCenterDevice MakeDevice(uint8_t address)
		{
			return RemotePowerCenterDevice(std::make_shared<JandyDeviceType>(JandyDeviceId(address)), Harness.HubLocatorRef());
		}

		std::shared_ptr<Kernel::AuxillaryDevice> AddAuxillary(JandyAuxillaryIds id)
		{
			auto device = Factory::JandyAuxillaryFactory::Instance().SerialAdapterDevice_CreateDevice(id, Auxillaries::JandyAuxillaryStatuses::Off);
			BOOST_REQUIRE(device.has_value());
			Harness.DataHub()->Devices.Add(device.value());
			return device.value();
		}

		void Send(uint8_t address, const std::vector<uint8_t>& lights)
		{
			Harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(address, static_cast<uint8_t>(Messages::JandyMessageIds::Status), lights));
		}
	};

	bool IsOn(const std::shared_ptr<Kernel::AuxillaryDevice>& device)
	{
		return Kernel::AuxillaryStatuses::On == device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::AuxillaryStatusTrait{});
	}
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_Devices_RemotePowerCenter, PowerCenterFixture)

BOOST_AUTO_TEST_CASE(Status_SetsTheRelaysOfItsBank)
{
	const auto b1 = AddAuxillary(JandyAuxillaryIds::Aux_B1);
	const auto b2 = AddAuxillary(JandyAuxillaryIds::Aux_B2);
	const auto b7 = AddAuxillary(JandyAuxillaryIds::Aux_B7);
	const auto c1 = AddAuxillary(JandyAuxillaryIds::Aux_C1);
	const auto d1 = AddAuxillary(JandyAuxillaryIds::Aux_D1);
	const auto bank_b = MakeDevice(0x28);
	const auto bank_c = MakeDevice(0x29);

	Send(0x28, { 0x41, 0x00, 0x00, 0x00, 0x00 });
	BOOST_CHECK(IsOn(b1));
	BOOST_CHECK(!IsOn(b2));

	Send(0x28, { 0x01, 0x01, 0x04, 0x00, 0x00 });
	BOOST_CHECK(!IsOn(b1));
	BOOST_CHECK(IsOn(b2));
	BOOST_CHECK(IsOn(b7));
	BOOST_CHECK(!IsOn(c1));

	Send(0x29, { 0x41, 0x00, 0x00, 0x00, 0x00 });
	BOOST_CHECK(IsOn(c1));
	BOOST_CHECK(!IsOn(d1));
}

BOOST_AUTO_TEST_CASE(Status_FlashingLight_KeepsTheState)
{
	const auto b1 = AddAuxillary(JandyAuxillaryIds::Aux_B1);
	const auto bank_b = MakeDevice(0x28);

	Send(0x28, { 0x41, 0x00, 0x00, 0x00, 0x00 });
	Send(0x28, { 0x81, 0x00, 0x00, 0x00, 0x00 });
	BOOST_CHECK(IsOn(b1));
}

// An RS-8 without remote power centers sent this to 0x2A after a restart.
BOOST_AUTO_TEST_CASE(Status_ForABankThatThePanelDoesNotHave_AddsNothing)
{
	const auto bank_d = MakeDevice(0x2A);
	const auto fourth = MakeDevice(0x2B);

	Send(0x2A, { 0x01, 0x00, 0x00, 0x40, 0x04 });
	Send(0x2B, { 0x41, 0x55, 0x55, 0x00, 0x00 });
	BOOST_CHECK(Harness.DataHub()->Auxillaries().empty());
}

BOOST_AUTO_TEST_CASE(Diagnostics_ShowTheBoardOnlyWhenItAnswers)
{
	// The app shows the relays also before it finds their auxillaries.
	const auto bank_b = MakeDevice(0x28);
	Send(0x28, { 0x41, 0x00, 0x00, 0x00, 0x00 });
	BOOST_CHECK(bank_b.DescribeDiagnostics().is_null());

	Harness.DataHub()->AnsweringPowerCenters[1] = true;
	const auto description = bank_b.DescribeDiagnostics();
	BOOST_CHECK_EQUAL(description["device_id"].get<std::string>(), "0x28");
	BOOST_CHECK_EQUAL(description["readings"]["relays_on"].dump(), R"(["B1"])");

	Send(0x28, { 0x01, 0x01, 0x00, 0x00, 0x00 });
	BOOST_CHECK_EQUAL(bank_b.DescribeDiagnostics()["readings"]["relays_on"].dump(), R"(["B2"])");
}

BOOST_AUTO_TEST_SUITE_END()
