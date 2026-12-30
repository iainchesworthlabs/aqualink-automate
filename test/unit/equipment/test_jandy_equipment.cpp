#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <boost/log/core.hpp>
#include <boost/make_shared.hpp>
#include <boost/test/unit_test.hpp>

#include "equipment/jandy_equipment.h"
#include "interfaces/idevice.h"
#include "jandy/jandy.h"
#include "jandy/devices/iaq_device.h"
#include "jandy/devices/iaq_direct_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/jandy_emulated_device_types.h"
#include "jandy/devices/serial_adapter_device.h"
#include "jandy/options/options_jandy.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"
#include "kernel/statistics_hub.h"
#include "logging/logging.h"
#include "logging/logging_severity_filter.h"
#include "logging/sinks/sink_console.h"
#include "messages/jandy_message_ack.h"
#include "messages/jandy_message_ids.h"
#include "messages/jandy_message_probe.h"
#include "messages/jandy_message_status.h"
#include "messages/serial_adapter/serial_adapter_message_dev_status.h"
#include "messages/iaq/iaq_message_control_data_response.h"
#include "messages/iaq/iaq_message_heartbeat.h"
#include "messages/iaq/iaq_message_poll.h"
#include "options/options_developer_options.h"
#include "options/options_settings.h"

#include "support/unit_test_hublocatorinjector.h"
#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;

namespace
{
	// Deserialise a framed+checksummed Jandy ACK addressed to `destination`,
	// then fire it through JandyMessage_Ack's static signal so any connected
	// JandyEquipment slot (wired via the variadic ConnectIdentify fold) runs
	// IdentifyAndAddDevice exactly as it would on the wire.
	void EmitAckTo(uint8_t destination)
	{
		// Two payload bytes => the frame is long enough for Ack to deserialise
		// (it reads indices 4 and 5), which is what sets the message Destination.
		const auto frame = Test::MessageBuilder::CreateValidChecksummedMessage(destination, 0x01, { 0x00, 0x00 });

		Messages::JandyMessage_Ack ack;
		const auto byte_span = std::as_bytes(std::span<const uint8_t>(frame.data(), frame.size()));
		BOOST_REQUIRE(ack.Deserialize(byte_span));
		BOOST_REQUIRE_EQUAL(static_cast<unsigned>(ack.Destination().Id()()), static_cast<unsigned>(destination));

		(*Messages::JandyMessage_Ack::GetSignal())(ack);
	}

	std::size_t DeviceCount(const Kernel::EquipmentHub& hub)
	{
		std::size_t count = 0;
		hub.ForEachDevice([&count](const Interfaces::IDevice&) { ++count; });
		return count;
	}
}

namespace
{
	template<typename MESSAGE>
	void EmitTo(uint8_t destination, Messages::JandyMessageIds id, const std::vector<uint8_t>& payload = {})
	{
		const auto frame = Test::MessageBuilder::CreateValidChecksummedMessage(destination, static_cast<uint8_t>(id), payload);

		MESSAGE message;
		BOOST_REQUIRE(message.Deserialize(std::as_bytes(std::span<const uint8_t>(frame.data(), frame.size()))));
		(*MESSAGE::GetSignal())(message);
	}

	void EmitIAQPoll(uint8_t destination) { EmitTo<Messages::IAQMessage_Poll>(destination, Messages::JandyMessageIds::IAQ_Poll); }
	void EmitIAQHeartbeat(uint8_t destination) { EmitTo<Messages::IAQMessage_Heartbeat>(destination, Messages::JandyMessageIds::IAQ_Heartbeat, { 0x08 }); }
	void EmitStatus(uint8_t destination) { EmitTo<Messages::JandyMessage_Status>(destination, Messages::JandyMessageIds::Status, { 0x00, 0x00, 0x00, 0x00, 0x00 }); }

	// Stands up an emulated IAQ; the hub owns it.
	Devices::IAQDevice* AddEmulatedIAQ(Test::HubLocatorInjector& hub_locator, uint8_t id)
	{
		auto device = std::make_unique<Devices::IAQDevice>(std::make_shared<Devices::JandyDeviceType>(Devices::JandyDeviceId(id)), hub_locator, true);
		auto* raw = device.get();
		hub_locator.Find<Kernel::EquipmentHub>()->AddDevice(std::move(device));
		return raw;
	}
}

BOOST_AUTO_TEST_SUITE(JandyEquipment_LateReplies_TestSuite)

BOOST_AUTO_TEST_CASE(SilentPanel_PausesOurReplies_AlsoForADeviceAddedLater)
{
	Test::HubLocatorInjector hub_locator;
	auto data_hub = hub_locator.Find<Kernel::DataHub>();
	Equipment::JandyEquipment equipment(hub_locator);
	const auto* iaq = AddEmulatedIAQ(hub_locator, 0xA1);

	// The controller speaks to a keypad that does not exist.
	EmitStatus(0x08);
	BOOST_CHECK(iaq->IsEmulationActive());
	EmitStatus(0x08);
	BOOST_CHECK(!iaq->IsEmulationActive());
	BOOST_CHECK(Devices::Capabilities::ReplyLimit::Silent == iaq->CurrentReplyLimit());
	BOOST_CHECK(!iaq->IsEmulationSuppressed());
	BOOST_CHECK(data_hub->RepliesPausedFor.has_value());

	const auto* later = AddEmulatedIAQ(hub_locator, 0xA2);
	BOOST_CHECK(later->IsEmulationActive());
	EmitIAQPoll(0x33);
	BOOST_CHECK(!later->IsEmulationActive());
}

// The guard must see each poll before the emulated device answers it.
BOOST_AUTO_TEST_CASE(MissedAnswer_FromARealEmulatedAdapter_LimitsItsReplies)
{
	using Devices::Capabilities::ReplyLimit;

	Test::HubLocatorInjector hub_locator;
	Equipment::JandyEquipment equipment(hub_locator);

	auto owned = std::make_unique<Devices::SerialAdapterDevice>(std::make_shared<Devices::JandyDeviceType>(Devices::JandyDeviceId(0x48)), hub_locator, true);
	auto* adapter = owned.get();
	hub_locator.Find<Kernel::EquipmentHub>()->AddDevice(std::move(owned));

	const auto send_and_get_polled = [adapter]
	{
		adapter->QueueSetpointCommand(Messages::SerialAdapter_SystemTemperatureCommands::POOLSP, 82);
		EmitStatus(0x48);
	};

	send_and_get_polled();
	EmitTo<Messages::SerialAdapterMessage_DevStatus>(0x48, Messages::JandyMessageIds::RSSA_DevStatus, { 0x05, 0x00, 0x52, 0x00 });
	BOOST_CHECK(ReplyLimit::None == adapter->CurrentReplyLimit());

	send_and_get_polled();
	EmitIAQPoll(0x33);
	BOOST_CHECK(ReplyLimit::EmptyOnly == adapter->CurrentReplyLimit());
}

// Through the full protocol stack, with several messages in one network read.
BOOST_AUTO_TEST_CASE(MessagesInOneRead_AreASignOnlyIfOneFollowsAPollOfOurDevice)
{
	using Devices::Capabilities::ReplyLimit;
	using Frame = std::vector<uint8_t>;

	const auto limit_after = [](bool is_network_link, const std::vector<Frame>& reads)
	{
		Test::MockReplayHarness harness;
		harness.DataHub()->IsNetworkLink = is_network_link;
		Equipment::JandyEquipment equipment(harness.HubLocatorRef());

		auto owned = std::make_unique<Devices::SerialAdapterDevice>(std::make_shared<Devices::JandyDeviceType>(Devices::JandyDeviceId(0x48)), harness.HubLocatorRef(), true);
		const auto* adapter = owned.get();
		harness.HubLocatorRef().Find<Kernel::EquipmentHub>()->AddDevice(std::move(owned));

		for (std::size_t i = 0; i < reads.size(); ++i)
		{
			if (0 != i)
			{
				std::this_thread::sleep_for(2 * Equipment::LateReplyGuard::SHORTEST_EXCHANGE);
			}
			harness.Replay(reads[i]);
		}
		return adapter->CurrentReplyLimit();
	};
	const auto join = [](Frame first, const Frame& second)
	{
		first.insert(first.end(), second.begin(), second.end());
		return first;
	};

	const Frame our_poll = Test::MessageBuilder::CreateValidChecksummedMessage(0x48, 0x02, { 0x00, 0x00, 0x00, 0x00, 0x00 });
	const Frame other_probe = Test::MessageBuilder::CreateValidChecksummedMessage(0x38, 0x00, {});

	// The controller had already moved on when our poll arrived. If the computer that runs this test
	// stops for a moment between the two messages, the sign is hidden, so try more than one time.
	bool is_sign_seen{ false };
	for (int attempt = 0; (attempt < 10) && !is_sign_seen; ++attempt)
	{
		is_sign_seen = (ReplyLimit::EmptyOnly == limit_after(true, { join(our_poll, other_probe) }));
	}
	BOOST_CHECK(is_sign_seen);

	// Our poll is the last message, and the next ones come after the time of a normal exchange.
	BOOST_CHECK(ReplyLimit::None == limit_after(true, { join(other_probe, our_poll), join(other_probe, other_probe) }));

	// A USB adapter, or a recording.
	BOOST_CHECK(ReplyLimit::None == limit_after(false, { join(our_poll, other_probe) }));
}

// Through the full protocol stack: a poll that the link held back gets no reply, and the command
// goes out at the next poll.
BOOST_AUTO_TEST_CASE(PollThatArrivedLate_IsNotAnswered_AndTheCommandWaits)
{
	const auto poll = Test::MessageBuilder::CreateValidChecksummedMessage(0x48, 0x02, { 0x00, 0x00, 0x00, 0x00, 0x00 });
	const std::span<const uint8_t> bytes{ poll };

	for (const bool is_network_link : { true, false })
	{
		Test::MockReplayHarness harness;
		harness.DataHub()->IsNetworkLink = is_network_link;
		Equipment::JandyEquipment equipment(harness.HubLocatorRef());

		auto owned = std::make_unique<Devices::SerialAdapterDevice>(std::make_shared<Devices::JandyDeviceType>(Devices::JandyDeviceId(0x48)), harness.HubLocatorRef(), true);
		auto* adapter = owned.get();
		harness.HubLocatorRef().Find<Kernel::EquipmentHub>()->AddDevice(std::move(owned));

		std::vector<std::vector<uint8_t>> replies;
		const boost::signals2::scoped_connection connection = Messages::JandyMessage_Ack::GetPublisher()->connect(
			[&](std::reference_wrapper<const Messages::JandyMessage_Ack> reply)
			{
				std::vector<uint8_t> contents;
				BOOST_CHECK(reply.get().SerializeContents(contents));
				replies.push_back(contents);
			});

		BOOST_REQUIRE(Devices::Capabilities::ActuationResult::Accepted == adapter->SetPoolSetpoint(28));

		harness.Replay(std::vector<uint8_t>(bytes.begin(), bytes.begin() + 5));
		std::this_thread::sleep_for(Equipment::LateArrivalDetector::HELD_BACK + std::chrono::milliseconds{ 2 });
		harness.Replay(std::vector<uint8_t>(bytes.begin() + 5, bytes.end()));
		BOOST_CHECK_EQUAL(replies.size(), is_network_link ? 0u : 1u);

		if (is_network_link)
		{
			BOOST_CHECK(Devices::Capabilities::ReplyLimit::None == adapter->CurrentReplyLimit());
			std::this_thread::sleep_for(Equipment::LateArrivalDetector::SAME_BURST + std::chrono::milliseconds{ 5 });
			harness.Replay(poll);
		}

		// The first of the two steps of a setpoint command.
		BOOST_REQUIRE_EQUAL(replies.size(), 1u);
		BOOST_CHECK_EQUAL(replies.front().at(0), 0x05);
		BOOST_CHECK_EQUAL(replies.front().at(1), 0x35);
	}
}

// The panel pauses after the submit key, and then asks for the number. It takes a missing answer as 0,
// so this message always gets one, also if it looks late or if the app sends no other replies.
BOOST_AUTO_TEST_CASE(TheNumberThatThePanelAsksFor_IsAlwaysSent)
{
	const auto poll = Test::MessageBuilder::CreateValidChecksummedMessage(0x30, 0x30, { 0x00 });
	const auto ask = Test::MessageBuilder::CreateValidChecksummedMessage(0x30, 0x31, { 0x00 });
	const std::span<const uint8_t> bytes{ ask };

	for (const bool are_replies_stopped : { false, true })
	{
		Test::MockReplayHarness harness;
		harness.DataHub()->IsNetworkLink = true;
		Equipment::JandyEquipment equipment(harness.HubLocatorRef());

		auto owned = std::make_unique<Devices::IAQDevice>(std::make_shared<Devices::JandyDeviceType>(Devices::JandyDeviceId(0x30)), harness.HubLocatorRef(), true);
		auto* iaq = owned.get();
		harness.HubLocatorRef().Find<Kernel::EquipmentHub>()->AddDevice(std::move(owned));

		std::vector<uint8_t> keys;
		int numbers{ 0 };
		const boost::signals2::scoped_connection key_connection = Messages::JandyMessage_Ack::GetPublisher()->connect(
			[&](std::reference_wrapper<const Messages::JandyMessage_Ack> reply)
			{
				std::vector<uint8_t> contents;
				BOOST_CHECK(reply.get().SerializeContents(contents));
				keys.push_back(contents.at(1));
			});
		const boost::signals2::scoped_connection number_connection = Messages::IAQMessage_ControlDataResponse::GetPublisher()->connect([&](auto) { ++numbers; });

		harness.Replay(poll);
		BOOST_REQUIRE(Devices::Capabilities::ActuationResult::Accepted == iaq->SetPoolSetpoint(28));
		for (int i = 0; (i < 20) && (keys.empty() || (0x80 != keys.back())); ++i)
		{
			std::this_thread::sleep_for(Equipment::LateReplyGuard::SHORTEST_EXCHANGE * 2);
			harness.Replay(poll);
		}
		BOOST_REQUIRE(!keys.empty() && (0x80 == keys.back()));

		if (are_replies_stopped)
		{
			iaq->LimitReplies(Devices::Capabilities::ReplyLimit::Silent);
		}

		harness.Replay(std::vector<uint8_t>(bytes.begin(), bytes.begin() + 5));
		std::this_thread::sleep_for(Equipment::LateArrivalDetector::HELD_BACK + std::chrono::milliseconds{ 2 });
		harness.Replay(std::vector<uint8_t>(bytes.begin() + 5, bytes.end()));
		BOOST_CHECK_EQUAL(numbers, 1);

		// Only once.
		harness.Replay(ask);
		BOOST_CHECK_EQUAL(numbers, 1);
	}
}

BOOST_AUTO_TEST_CASE(NoEmulatedDevice_NoPause)
{
	Test::HubLocatorInjector hub_locator;
	Equipment::JandyEquipment equipment(hub_locator);

	EmitStatus(0x08);
	EmitStatus(0x08);
	BOOST_CHECK(!hub_locator.Find<Kernel::DataHub>()->RepliesPausedFor.has_value());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(JandyEquipment_RealIAqualink_TestSuite)

BOOST_AUTO_TEST_CASE(AnsweredPolls_StopTheEmulatedIAQ)
{
	Test::HubLocatorInjector hub_locator;
	Equipment::JandyEquipment equipment(hub_locator);
	const auto* iaq = AddEmulatedIAQ(hub_locator, 0xA1);

	for (int i = 0; i < 2; ++i)
	{
		EmitIAQPoll(0x33);
		EmitAckTo(0x00);
	}
	BOOST_CHECK(iaq->IsEmulationActive());

	EmitIAQPoll(0x33);
	EmitAckTo(0x00);
	BOOST_CHECK(!iaq->IsEmulationActive());
}

BOOST_AUTO_TEST_CASE(AnsweredHeartbeats_StopTheEmulatedIAQ_AlsoOneAddedLater)
{
	Test::HubLocatorInjector hub_locator;
	Equipment::JandyEquipment equipment(hub_locator);

	for (int i = 0; i < 3; ++i)
	{
		EmitIAQHeartbeat(0xA3);
		EmitAckTo(0x00);
	}

	const auto* iaq = AddEmulatedIAQ(hub_locator, 0xA1);
	BOOST_CHECK(iaq->IsEmulationActive());

	EmitIAQHeartbeat(0xA3);
	EmitAckTo(0x00);
	BOOST_CHECK(!iaq->IsEmulationActive());
}

BOOST_AUTO_TEST_CASE(PollsWithoutAnAck_DoNotStopTheEmulatedIAQ)
{
	// The controller polls 0x31 although there is no device there. The ACKs that follow
	// belong to the Serial Adapter.
	Test::HubLocatorInjector hub_locator;
	Equipment::JandyEquipment equipment(hub_locator);
	const auto* iaq = AddEmulatedIAQ(hub_locator, 0xA1);

	for (int i = 0; i < 10; ++i)
	{
		EmitIAQPoll(0x31);
		EmitStatus(0x48);
		EmitAckTo(0x00);
	}
	BOOST_CHECK(iaq->IsEmulationActive());
}

BOOST_AUTO_TEST_CASE(OccasionalLateAcks_DoNotStopTheEmulatedIAQ)
{
	// A late reply from a different device can arrive in the slot of an address where there is no
	// device. That can happen many times in weeks, but not for consecutive polls.
	Test::HubLocatorInjector hub_locator;
	Equipment::JandyEquipment equipment(hub_locator);
	const auto* iaq = AddEmulatedIAQ(hub_locator, 0xA1);

	for (int i = 0; i < 10; ++i)
	{
		EmitIAQPoll(0x31);
		EmitAckTo(0x00);
		EmitIAQPoll(0x31);
		EmitStatus(0x48);
	}
	BOOST_CHECK(iaq->IsEmulationActive());
}

BOOST_AUTO_TEST_CASE(PollsToEmptyAddresses_DoNotHideARealIAqualink)
{
	Test::HubLocatorInjector hub_locator;
	Equipment::JandyEquipment equipment(hub_locator);
	const auto* iaq = AddEmulatedIAQ(hub_locator, 0xA1);

	for (int i = 0; i < 3; ++i)
	{
		EmitIAQPoll(0x33);
		EmitAckTo(0x00);
		EmitIAQPoll(0x31);
		EmitStatus(0x48);
	}
	BOOST_CHECK(!iaq->IsEmulationActive());
}

BOOST_AUTO_TEST_CASE(EchoOfOurOwnReplies_DoesNotStopTheEmulatedIAQ)
{
	Test::HubLocatorInjector hub_locator;
	Equipment::JandyEquipment equipment(hub_locator);
	const auto* iaq = AddEmulatedIAQ(hub_locator, 0x33);

	for (int i = 0; i < 10; ++i)
	{
		EmitIAQPoll(0x33);
		EmitAckTo(0x00);
	}
	BOOST_CHECK(iaq->IsEmulationActive());
}

BOOST_AUTO_TEST_CASE(PresenceGatingDisabled_KeepsTheEmulatedIAQ)
{
	Test::HubLocatorInjector hub_locator;
	hub_locator.Find<Kernel::DataHub>()->PresenceGatingDisabled = true;
	Equipment::JandyEquipment equipment(hub_locator);
	const auto* iaq = AddEmulatedIAQ(hub_locator, 0xA1);

	for (int i = 0; i < 10; ++i)
	{
		EmitIAQPoll(0x33);
		EmitAckTo(0x00);
	}
	BOOST_CHECK(iaq->IsEmulationActive());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(JandyEquipment_ExtraPanels_TestSuite)

namespace
{
	struct ExtraPanelsFixture : public Test::HubLocatorInjector
	{
		void Select(const Kernel::PanelFeatureSwitches& features) { Find<Kernel::DataHub>()->PanelFeatures = features; }

		void ShowRevision(const std::string& revision) { Find<Kernel::DataHub>()->EquipmentVersions.Set("Revision", revision); }

		static void Probe(uint8_t address) { EmitTo<Messages::JandyMessage_Probe>(address, Messages::JandyMessageIds::Probe); }

		// The controller probes the address, gets no answer, and goes on.
		static void ProbeWithNoAnswer(uint8_t address, int times = 3)
		{
			for (int i = 0; i < times; ++i)
			{
				Probe(address);
				EmitStatus(0x48);
			}
		}

		const Interfaces::IDevice* DeviceAt(uint8_t address)
		{
			return Find<Kernel::EquipmentHub>()->FindDevice([address](const Interfaces::IDevice& device)
				{
					return device.DeviceId() == Devices::JandyDeviceType(Devices::JandyDeviceId(address));
				});
		}
	};

	using enum Kernel::FeatureSwitch;
	constexpr Kernel::PanelFeatureSwitches TOUCH_ONLY{ .fast_touch_panel = Auto };
	constexpr Kernel::PanelFeatureSwitches BOTH{ .fast_touch_panel = Auto, .direct_setpoints = Auto };
	constexpr Kernel::PanelFeatureSwitches ALL_AUTO{ .fast_touch_panel = Auto, .direct_setpoints = Auto, .direct_switching = Auto, .change_notices = Auto };

	void EmitRealIAqualink(int exchanges = 3)
	{
		for (int i = 0; i < exchanges; ++i)
		{
			EmitIAQHeartbeat(0xA3);
			EmitAckTo(0x00);
		}
	}
}

// The panel sends each status page to only one iAqualink. With 0x30 and 0xA0 on, a real one got no
// pages and was offline. With 0x30 only, a REV T panel sent it all its pages.
BOOST_FIXTURE_TEST_CASE(OnlyTheTouchPanel_IsAutomaticBesideARealIAqualink, ExtraPanelsFixture)
{
	Select(ALL_AUTO);
	Equipment::JandyEquipment equipment(*this);
	EmitRealIAqualink();
	ShowRevision("REV T");

	ProbeWithNoAnswer(0x30);
	const auto* panel = dynamic_cast<const Devices::IAQDevice*>(DeviceAt(0x30));
	BOOST_REQUIRE(nullptr != panel);
	EmitRealIAqualink();
	BOOST_CHECK(panel->IsEmulationActive());

	ProbeWithNoAnswer(0x31, 5);
	for (const uint8_t address : { 0x31, 0xA0, 0xA1 })
	{
		BOOST_CHECK(nullptr == DeviceAt(address));
	}
}

BOOST_FIXTURE_TEST_CASE(ATouchPanelAlone_StaysWhenARealIAqualinkAppears, ExtraPanelsFixture)
{
	Select(TOUCH_ONLY);
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV T");
	ProbeWithNoAnswer(0x30);

	const auto* panel = dynamic_cast<const Devices::IAQDevice*>(DeviceAt(0x30));
	BOOST_REQUIRE((nullptr != panel) && (nullptr == DeviceAt(0xA0)));
	EmitRealIAqualink();
	BOOST_CHECK(panel->IsEmulationActive());
}

BOOST_FIXTURE_TEST_CASE(NoAutomaticPanel_BesideARealIAqualinkOnAnOlderPanel, ExtraPanelsFixture)
{
	Select(ALL_AUTO);
	Equipment::JandyEquipment equipment(*this);
	EmitRealIAqualink();
	ShowRevision("REV S");

	ProbeWithNoAnswer(0x30, 5);
	ProbeWithNoAnswer(0x31, 5);
	for (const uint8_t address : { 0x30, 0x31, 0xA0, 0xA1 })
	{
		BOOST_CHECK(nullptr == DeviceAt(address));
	}
}

BOOST_FIXTURE_TEST_CASE(ARealIAqualinkThatAppearsLater_StopsTheAutomaticPanels, ExtraPanelsFixture)
{
	Select(ALL_AUTO);
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV T");
	ProbeWithNoAnswer(0x30);

	const auto* panel = dynamic_cast<const Devices::IAQDevice*>(DeviceAt(0x30));
	const auto* direct = dynamic_cast<const Devices::IAQDirectDevice*>(DeviceAt(0xA0));
	BOOST_REQUIRE((nullptr != panel) && (nullptr != direct));

	EmitRealIAqualink(2);
	BOOST_CHECK(panel->IsEmulationActive() && direct->IsEmulationActive());

	EmitRealIAqualink(1);
	BOOST_CHECK(!panel->IsEmulationActive());
	BOOST_CHECK(!direct->IsEmulationActive());

	// They do not come back at a different address.
	ProbeWithNoAnswer(0x31, 5);
	BOOST_CHECK(nullptr == DeviceAt(0x31));
}

BOOST_FIXTURE_TEST_CASE(APerson_CanTurnAFeatureOnBesideARealIAqualink, ExtraPanelsFixture)
{
	Select({ .fast_touch_panel = On, .direct_setpoints = On, .direct_switching = Auto, .change_notices = Auto });
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV T");
	ProbeWithNoAnswer(0x30);

	const auto* panel = dynamic_cast<const Devices::IAQDevice*>(DeviceAt(0x30));
	const auto* direct = dynamic_cast<const Devices::IAQDirectDevice*>(DeviceAt(0xA0));
	BOOST_REQUIRE((nullptr != panel) && (nullptr != direct));
	BOOST_CHECK(direct->DescribeDiagnostics()["change_notices"].get<bool>());

	EmitRealIAqualink();
	BOOST_CHECK(panel->IsEmulationActive() && direct->IsEmulationActive());
	const auto diagnostics = direct->DescribeDiagnostics();
	BOOST_CHECK(diagnostics["setpoints"].get<bool>());
	BOOST_CHECK(!diagnostics["switching"].get<bool>());
	BOOST_CHECK(!diagnostics["change_notices"].get<bool>());
}

BOOST_FIXTURE_TEST_CASE(OnlyTheTouchPanel_BesideARealIAqualink, ExtraPanelsFixture)
{
	Select({ .fast_touch_panel = On, .direct_setpoints = Auto, .direct_switching = Auto, .change_notices = Auto });
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV T");
	EmitRealIAqualink();
	ProbeWithNoAnswer(0x30);

	BOOST_CHECK(nullptr != dynamic_cast<const Devices::IAQDevice*>(DeviceAt(0x30)));
	BOOST_CHECK(nullptr == DeviceAt(0xA0));
}

// Some buses show a real iAqualink where there is none.
BOOST_FIXTURE_TEST_CASE(PresenceGatingDisabled_KeepsTheAutomaticPanel, ExtraPanelsFixture)
{
	Find<Kernel::DataHub>()->PresenceGatingDisabled = true;
	Select(ALL_AUTO);
	Equipment::JandyEquipment equipment(*this);
	EmitRealIAqualink();
	ShowRevision("REV T");
	ProbeWithNoAnswer(0x30);
	BOOST_CHECK(nullptr != DeviceAt(0x30));
}

BOOST_FIXTURE_TEST_CASE(AFreeAddress_GetsAnEmulatedPanel, ExtraPanelsFixture)
{
	Select(TOUCH_ONLY);
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV T");

	ProbeWithNoAnswer(0x30, 2);
	BOOST_CHECK(nullptr == DeviceAt(0x30));
	ProbeWithNoAnswer(0x30, 1);

	const auto* panel = dynamic_cast<const Devices::IAQDevice*>(DeviceAt(0x30));
	BOOST_REQUIRE(nullptr != panel);
	BOOST_CHECK(panel->IsEmulationActive());
	BOOST_CHECK(nullptr == DeviceAt(0xA0));

	// One is sufficient.
	ProbeWithNoAnswer(0x31);
	BOOST_CHECK(nullptr == DeviceAt(0x31));
}

BOOST_FIXTURE_TEST_CASE(NoPanel_IfOffOrTheRevisionIsTooOldOrNotKnown, ExtraPanelsFixture)
{
	{
		Equipment::JandyEquipment equipment(*this);
		ShowRevision("REV T");
		ProbeWithNoAnswer(0x30);
		BOOST_CHECK(nullptr == DeviceAt(0x30));
	}

	Select(TOUCH_ONLY);
	Equipment::JandyEquipment equipment(*this);
	for (const auto* revision : { "", "REV P" })
	{
		ShowRevision(revision);
		ProbeWithNoAnswer(0x30);
		BOOST_CHECK(nullptr == DeviceAt(0x30));
	}
}

BOOST_FIXTURE_TEST_CASE(AnAddressInUse_IsNotTaken, ExtraPanelsFixture)
{
	Select(BOTH);
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV T");

	// A real panel answers at 0x30, and the app already emulates 0xA1, the other half of 0x31.
	AddEmulatedIAQ(*this, 0xA1);
	Probe(0x30);
	EmitAckTo(0x00);
	ProbeWithNoAnswer(0x30);
	ProbeWithNoAnswer(0x31);
	BOOST_CHECK(nullptr == DeviceAt(0x30));
	BOOST_CHECK(nullptr == DeviceAt(0x31));

	ProbeWithNoAnswer(0x32);
	BOOST_CHECK(nullptr != dynamic_cast<const Devices::IAQDevice*>(DeviceAt(0x32)));
	BOOST_CHECK(nullptr != dynamic_cast<const Devices::IAQDirectDevice*>(DeviceAt(0xA2)));
}

// After a quick restart, the controller still polls the panel that the app emulated before.
BOOST_FIXTURE_TEST_CASE(TheAddressFromBeforeARestart_IsFreeAfterNewProbes, ExtraPanelsFixture)
{
	Select(BOTH);
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV T");

	ProbeWithNoAnswer(0x30, 2);
	EmitIAQPoll(0x30);
	EmitIAQHeartbeat(0xA0);
	EmitIAQPoll(0x30);
	EmitStatus(0x48);
	BOOST_CHECK(nullptr == DeviceAt(0x30));
	BOOST_CHECK(nullptr == DeviceAt(0xA0));

	ProbeWithNoAnswer(0x30, 2);
	BOOST_CHECK(nullptr == DeviceAt(0x30));
	ProbeWithNoAnswer(0x30, 1);
	BOOST_CHECK(nullptr != dynamic_cast<const Devices::IAQDirectDevice*>(DeviceAt(0xA0)));
	const auto* panel = dynamic_cast<const Devices::IAQDevice*>(DeviceAt(0x30));
	BOOST_REQUIRE(nullptr != panel);
	BOOST_CHECK(panel->IsEmulated());
}

// A real panel that answered one time keeps its address, also if it is silent later.
BOOST_FIXTURE_TEST_CASE(ARealPanel_IsOnlyWatched_AndKeepsItsAddress, ExtraPanelsFixture)
{
	Select(TOUCH_ONLY);
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV T");

	EmitIAQPoll(0x30);
	EmitAckTo(0x00);
	EmitIAQHeartbeat(0xA1);
	EmitAckTo(0x00);
	EmitIAQPoll(0x30);

	ProbeWithNoAnswer(0x30);
	ProbeWithNoAnswer(0x31);
	const auto* panel = dynamic_cast<const Devices::IAQDevice*>(DeviceAt(0x30));
	BOOST_REQUIRE(nullptr != panel);
	BOOST_CHECK(!panel->IsEmulated());
	BOOST_CHECK(nullptr == DeviceAt(0x31));
}

BOOST_FIXTURE_TEST_CASE(TheDirectPanel_HasOnlyTheFeaturesThatAreOn, ExtraPanelsFixture)
{
	Select({ .fast_touch_panel = Auto, .change_notices = Auto });
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV T");
	ProbeWithNoAnswer(0x30);

	const auto* direct = dynamic_cast<const Devices::IAQDirectDevice*>(DeviceAt(0xA0));
	BOOST_REQUIRE(nullptr != direct);
	const auto diagnostics = direct->DescribeDiagnostics();
	BOOST_CHECK(!diagnostics["setpoints"].get<bool>());
	BOOST_CHECK(!diagnostics["switching"].get<bool>());
	BOOST_CHECK(diagnostics["change_notices"].get<bool>());
}

// By default, the revision of the panel decides.
BOOST_FIXTURE_TEST_CASE(TheRevision_SelectsTheFeatures, ExtraPanelsFixture)
{
	// The direct commands are not known before REV T.
	Select(ALL_AUTO);
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV Q");
	ProbeWithNoAnswer(0x30);
	BOOST_CHECK(nullptr != dynamic_cast<const Devices::IAQDevice*>(DeviceAt(0x30)));
	BOOST_CHECK(nullptr == DeviceAt(0xA0));

	Test::HubLocatorInjector newer;
	newer.Find<Kernel::DataHub>()->PanelFeatures = ALL_AUTO;
	newer.Find<Kernel::DataHub>()->EquipmentVersions.Set("Revision", "REV Yg");
	Equipment::JandyEquipment newer_equipment(newer);
	ProbeWithNoAnswer(0x31);
	const auto* direct = newer.Find<Kernel::EquipmentHub>()->FindDevice([](const Interfaces::IDevice& device)
		{
			return device.DeviceId() == Devices::JandyDeviceType(Devices::JandyDeviceId(0xA1));
		});
	BOOST_REQUIRE(nullptr != direct);
	const auto diagnostics = dynamic_cast<const Devices::IAQDirectDevice&>(*direct).DescribeDiagnostics();
	BOOST_CHECK(diagnostics["setpoints"].get<bool>());
	BOOST_CHECK(diagnostics["switching"].get<bool>());
	BOOST_CHECK(diagnostics["change_notices"].get<bool>());
}

BOOST_FIXTURE_TEST_CASE(APerson_CanTurnAFeatureOnForAnOldRevision, ExtraPanelsFixture)
{
	Select({ .fast_touch_panel = On, .direct_setpoints = On, .direct_switching = Auto });
	Equipment::JandyEquipment equipment(*this);
	ProbeWithNoAnswer(0x30);
	BOOST_CHECK(nullptr == DeviceAt(0x30));   // the revision is not known yet

	ShowRevision("REV R");
	ProbeWithNoAnswer(0x30, 1);
	const auto* direct = dynamic_cast<const Devices::IAQDirectDevice*>(DeviceAt(0xA0));
	BOOST_REQUIRE(nullptr != direct);
	const auto diagnostics = direct->DescribeDiagnostics();
	BOOST_CHECK(diagnostics["setpoints"].get<bool>());
	BOOST_CHECK(!diagnostics["switching"].get<bool>());
}

BOOST_FIXTURE_TEST_CASE(NoAutomaticPanel_InAReplayOrBesideOurOwnTouchPanel, ExtraPanelsFixture)
{
	Select(BOTH);
	ShowRevision("REV T");
	Equipment::JandyEquipment equipment(*this);

	Find<Kernel::DataHub>()->IsReplay = true;
	ProbeWithNoAnswer(0x30);
	BOOST_CHECK(nullptr == DeviceAt(0x30));

	Find<Kernel::DataHub>()->IsReplay = false;
	AddEmulatedIAQ(*this, 0x33);
	ProbeWithNoAnswer(0x30);
	BOOST_CHECK(nullptr == DeviceAt(0x30));

	Select({ .fast_touch_panel = On });
	ProbeWithNoAnswer(0x30);
	BOOST_CHECK(nullptr != DeviceAt(0x30));
}

// The heartbeats that the app answers do not show a real iAqualink.
BOOST_FIXTURE_TEST_CASE(EchoOfTheDirectPanel_IsNotARealIAqualink, ExtraPanelsFixture)
{
	Select(BOTH);
	Equipment::JandyEquipment equipment(*this);
	ShowRevision("REV T");
	ProbeWithNoAnswer(0x30);
	const auto* other = AddEmulatedIAQ(*this, 0xA1);

	for (int i = 0; i < 5; ++i)
	{
		EmitIAQHeartbeat(0xA0);
		EmitAckTo(0x00);
	}
	BOOST_CHECK(other->IsEmulationActive());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(JandyEquipment_TestSuite)

// =============================================================================
// Dispatch: a supported destination class creates exactly one device and a
// duplicate destination is not re-added (exercises the variadic ConnectIdentify
// fold + IdentifyAndAddDevice + the single-lookup stats path).
// =============================================================================

BOOST_AUTO_TEST_CASE(SupportedClass_AddsDeviceOnce_DuplicateNotReadded)
{
	Test::HubLocatorInjector hub_locator;
	auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();
	auto stats_hub = hub_locator.Find<Kernel::StatisticsHub>();

	Equipment::JandyEquipment equipment(hub_locator);

	BOOST_REQUIRE_EQUAL(DeviceCount(*equipment_hub), 0U);

	// 0x38 is an LX_Heater id -> one HeaterDevice is created.
	EmitAckTo(0x38);
	BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 1U);

	// Same destination again -> DeviceExists short-circuits, no second device.
	EmitAckTo(0x38);
	BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 1U);

	// Both ACKs were still counted in the per-id statistics.
	BOOST_CHECK_EQUAL(stats_hub->MessageCounts[Messages::JandyMessageIds::Ack].Count(), 2U);
}

// =============================================================================
// Unsupported device classes are tolerated (no device created) and, with the
// once-per-class rate limiting, repeated messages to the same unsupported class
// do not create devices or crash.
// =============================================================================

BOOST_AUTO_TEST_CASE(UnsupportedClass_CreatesNoDevice_AndIsRateLimited)
{
	Test::HubLocatorInjector hub_locator;
	auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();
	auto stats_hub = hub_locator.Find<Kernel::StatisticsHub>();

	Equipment::JandyEquipment equipment(hub_locator);

	// 0x84 / 0x85 are Chem_Analyzer ids -> recognised at the id layer but with no device
	// case in IdentifyAndAddDevice, so no device is created. (SpaRemote 0x20 is no longer a
	// valid example here -- it is now recognised as a spaside-remote keypad.)
	EmitAckTo(0x84);
	EmitAckTo(0x85);

	BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 0U);
	BOOST_CHECK_EQUAL(stats_hub->MessageCounts[Messages::JandyMessageIds::Ack].Count(), 2U);
}

// =============================================================================
// Spaside remotes are recognised: "Dual Spa Switch" (2x4rem, 0x10) and "Spa Link"
// (8button, 0x20) are spa-side keypads and each gets a device on the bus.
// =============================================================================

BOOST_AUTO_TEST_CASE(SpasideRemotes_AreRecognisedAsDevices)
{
	Test::HubLocatorInjector hub_locator;
	auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();

	Equipment::JandyEquipment equipment(hub_locator);

	EmitAckTo(0x10);   // Dual Spa Switch (2x4rem)
	EmitAckTo(0x20);   // Spa Link (8button)

	BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 2U);
}

// =============================================================================
// Lifetime: JandyEquipment holds a NON-owning raw pointer to the EquipmentHub
// (no shared_ptr back-edge). Once the equipment and the owning HubLocator go
// out of scope, a weak_ptr to the hub must expire -- proving there is no
// reference cycle keeping the hub (and, transitively, the equipment/devices)
// alive at shutdown.
// =============================================================================

BOOST_AUTO_TEST_CASE(NoReferenceCycle_HubExpiresAfterScope)
{
	std::weak_ptr<Kernel::EquipmentHub> hub_observer;

	{
		Test::HubLocatorInjector hub_locator;
		auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();
		hub_observer = equipment_hub;

		Equipment::JandyEquipment equipment(hub_locator);

		// Drive a message so the equipment actually touches the hub via its raw
		// pointer (a shared_ptr back-edge, if reintroduced, would be taken here).
		EmitAckTo(0x38);
		BOOST_REQUIRE(!hub_observer.expired());

		// Release the local strong reference; the locator still owns the hub.
		equipment_hub.reset();
		BOOST_REQUIRE(!hub_observer.expired());
	}

	// Equipment + locator destroyed: nothing should still reference the hub.
	BOOST_CHECK(hub_observer.expired());
}

// =============================================================================
// Every supported destination class drives its own arm of the IdentifyAndAddDevice
// switch (a distinct device subtype per class). Each address below lands in exactly
// one arm (see the known-ids table): 0x30 AqualinkTouch, 0xA0 IAQ, 0x40 OneTouch,
// 0x60 PDA, 0x08 RS_Keypad, 0x48 SerialAdapter, 0x78 ePump, 0x80 Chemlink,
// 0x90 LaminarController, 0xF0 Jandy_Light. Each must create exactly one device.
// =============================================================================

BOOST_AUTO_TEST_CASE(EachSupportedClass_CreatesExactlyOneDevice)
{
    Test::HubLocatorInjector hub_locator;
    auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();

    Equipment::JandyEquipment equipment(hub_locator);

    const std::vector<uint8_t> one_per_class{
        0x30,  // AqualinkTouch (iAqualink2 UI) -> IAQDevice
        0xA0,  // IAQ                            -> IAQDevice
        0x40,  // OneTouch                       -> OneTouchDevice
        0x60,  // PDA                            -> PDADevice
        0x08,  // RS_Keypad                      -> KeypadDevice
        0x48,  // SerialAdapter                  -> SerialAdapterDevice
        0x78,  // Jandy_ePump                    -> EPumpDevice
        0x80,  // Chemlink                       -> ChemlinkDevice
        0x90,  // LaminarController              -> LaminarControllerDevice
        0xF0,  // Jandy_Light                    -> LightsDevice
    };

    for (const auto id : one_per_class)
    {
        EmitAckTo(id);
    }

    // One device for each class, proving each switch arm ran once.
    BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), one_per_class.size());
}

BOOST_AUTO_TEST_CASE(RemotePowerCenters_AreFoundByTheirAnswers)
{
	Test::HubLocatorInjector hub_locator;
	Equipment::JandyEquipment equipment(hub_locator);
	const auto& answering = hub_locator.Find<Kernel::DataHub>()->AnsweringPowerCenters;

	for (int i = 0; i < 5; ++i)
	{
		BOOST_CHECK(!answering[2]);
		EmitStatus(0x28);          // nobody answers
		EmitStatus(0x29);
		EmitAckTo(0x00);
		EmitStatus(0x2B);          // answers, but has no auxiliaries
		EmitAckTo(0x00);
		EmitStatus(0x2A);
		if (4 != i)
		{
			EmitAckTo(0x00);       // not five in a row
		}
		EmitStatus(0x48);
		EmitAckTo(0x00);
	}

	BOOST_CHECK(!answering[1]);
	BOOST_CHECK(answering[2]);
	BOOST_CHECK(!answering[3]);
}

// The messages when a ChemLink connects. The panel asks for each group of settings one time, and
// the request for the ORP settings is the one that adds the device.
BOOST_AUTO_TEST_CASE(ChemlinkConnects_AllSettingsAreRead)
{
    Test::MockReplayHarness harness;
    Equipment::JandyEquipment equipment(harness.HubLocatorRef());

    harness.Replay({
        Test::MessageBuilder::CreateValidChecksummedMessage(0x80, 0x00, {}),
        Test::MessageBuilder::CreateValidChecksummedMessage(0x00, 0x01, { 0x00, 0x00 }),
        Test::MessageBuilder::CreateValidChecksummedMessage(0x80, 0x20, {}),
        Test::MessageBuilder::CreateValidChecksummedMessage(0x00, 0x22, { 0x20, 0x02, 0x07, 0x2d, 0x4b, 0x50, 0x3c, 0x00, 0x01, 0x0c, 0x16 }),
        Test::MessageBuilder::CreateValidChecksummedMessage(0x80, 0x01, {}),
        Test::MessageBuilder::CreateValidChecksummedMessage(0x00, 0x22, { 0x01, 0x02, 0x07, 0x2d, 0x46, 0x50, 0x3c, 0x00, 0x09, 0x1d, 0x03, 0x0f, 0x00 }) });

    const auto& settings = harness.DataHub()->ChemistryController();
    BOOST_REQUIRE(settings.has_value());
    BOOST_CHECK(settings->Orp.has_value());
    BOOST_CHECK(settings->Ph.has_value());
}

// =============================================================================
// --decode-to-master: a frame addressed TO the master (class AqualinkMaster,
// 0x00-0x03) is surfaced for observe-only analysis and creates no device. Only
// reachable when JandyEquipment is constructed with decode_to_master = true.
// =============================================================================

BOOST_AUTO_TEST_CASE(DecodeToMaster_MasterAddressedFrame_LoggedAndCreatesNoDevice)
{
    Test::HubLocatorInjector hub_locator;
    auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();

    Equipment::JandyEquipment equipment(hub_locator, /*decode_to_master=*/true);

    // 0x01 is an AqualinkMaster id; with decode-to-master on it takes the observe-only branch.
    EmitAckTo(0x01);

    BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 0U);
}

BOOST_AUTO_TEST_SUITE_END()

// =============================================================================
// Jandy::Configure -- the top-level equipment wiring driven from parsed Settings.
// Adds the JandyEquipment to the hub, then (depending on flags) either defers to
// the auto-startup coordinator, disables emulation, or stands up the statically
// CLI-configured emulated-device set. These tests build a Settings map directly
// (bypassing program_options) and assert the resulting hub / DataHub state.
// =============================================================================

BOOST_AUTO_TEST_SUITE(JandyConfigure_TestSuite)

namespace
{
	// A Settings with the given JandySettings and (optionally) DeveloperSettings so
	// Jandy::Configure can look both areas up by name.
	Options::Settings MakeSettings(const Jandy::Options::JandySettings& jandy,
		const Options::Developer::DeveloperSettings& developer = {})
	{
		Options::Settings settings;
		settings.Set(Jandy::Options::JandySettings::AreaName(), jandy);
		settings.Set(Options::Developer::DeveloperSettings::AreaName(), developer);
		return settings;
	}
}

BOOST_AUTO_TEST_CASE(Configure_MissingJandySettings_IsANoOp)
{
	// No Jandy area in the settings map -> Configure logs an error and returns before touching the
	// EquipmentHub (no JandyEquipment registered).
	Test::HubLocatorInjector hub_locator;
	auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();

	Options::Settings settings;   // empty -- no Jandy area

	Jandy::Configure(hub_locator, settings);

	BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 0U);
}

BOOST_AUTO_TEST_CASE(Configure_DefaultSettings_AddsEquipmentButNoStaticDevices)
{
	// Defaults: emulation enabled, auto-startup off, but no emulated_devices configured -> the
	// JandyEquipment is registered and the static device loop stands nothing up.
	Test::HubLocatorInjector hub_locator;
	auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();
	auto data_hub = hub_locator.Find<Kernel::DataHub>();

	Jandy::Options::JandySettings jandy;   // all defaults
	auto settings = MakeSettings(jandy);

	Jandy::Configure(hub_locator, settings);

	// No emulated devices, and neither disable flag was set.
	BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 0U);
	BOOST_CHECK(!data_hub->EmulationDisabled);
	BOOST_CHECK(!data_hub->PresenceGatingDisabled);
}

BOOST_AUTO_TEST_CASE(Configure_DecodeToMaster_IsWiredFromDeveloperSettings)
{
	// The developer decode-to-master flag flows through into Configure's observe-only wiring path
	// (the branch that logs and passes decode_to_master into JandyEquipment). Configure must still
	// complete cleanly with the flag on.
	Test::HubLocatorInjector hub_locator;

	Jandy::Options::JandySettings jandy;
	Options::Developer::DeveloperSettings developer;
	developer.decode_to_master_enabled = true;

	auto settings = MakeSettings(jandy, developer);

	BOOST_CHECK_NO_THROW(Jandy::Configure(hub_locator, settings));
}

BOOST_AUTO_TEST_CASE(Configure_DisableEmulation_SetsDataHubFlag_AndSkipsStaticDevices)
{
	Test::HubLocatorInjector hub_locator;
	auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();
	auto data_hub = hub_locator.Find<Kernel::DataHub>();

	Jandy::Options::JandySettings jandy;
	jandy.disable_emulation = true;
	// Even with configured emulated devices, disable_emulation short-circuits the static loop.
	jandy.emulated_devices.emplace_back(Devices::JandyEmulatedDeviceTypes::OneTouch,
		Devices::JandyDeviceType(Devices::JandyDeviceId(0x41)));

	auto settings = MakeSettings(jandy);

	Jandy::Configure(hub_locator, settings);

	BOOST_CHECK(data_hub->EmulationDisabled);
	BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 0U);   // static device loop skipped
}

BOOST_AUTO_TEST_CASE(Configure_DisablePresenceGating_SetsDataHubFlag)
{
	Test::HubLocatorInjector hub_locator;
	auto data_hub = hub_locator.Find<Kernel::DataHub>();

	Jandy::Options::JandySettings jandy;
	jandy.disable_presence_gating = true;

	auto settings = MakeSettings(jandy);

	Jandy::Configure(hub_locator, settings);

	BOOST_CHECK(data_hub->PresenceGatingDisabled);
}

BOOST_AUTO_TEST_CASE(Configure_AutoStartup_DefersStaticDeviceSelection)
{
	// Auto-startup on: the static, CLI-configured device set is skipped (the coordinator wired on
	// the io_context stands the emulation up dynamically instead). Any configured emulated_devices
	// are ignored here.
	Test::HubLocatorInjector hub_locator;
	auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();

	Jandy::Options::JandySettings jandy;
	jandy.auto_startup = true;
	jandy.emulated_devices.emplace_back(Devices::JandyEmulatedDeviceTypes::IAQ,
		Devices::JandyDeviceType(Devices::JandyDeviceId(0x33)));

	auto settings = MakeSettings(jandy);

	Jandy::Configure(hub_locator, settings);

	BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 0U);   // deferred to the coordinator
}

BOOST_AUTO_TEST_CASE(Configure_StaticEmulatedDevices_StandsUpEachConfiguredType)
{
	// The static path: with emulation enabled and auto-startup off, each configured
	// (controller_type, device_type) pair stands a device up in the hub. Exercises the OneTouch
	// (setpoint-refresh) and IAQ switch arms.
	Test::HubLocatorInjector hub_locator;
	auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();

	Jandy::Options::JandySettings jandy;
	jandy.emulated_devices.emplace_back(Devices::JandyEmulatedDeviceTypes::OneTouch,
		Devices::JandyDeviceType(Devices::JandyDeviceId(0x41)));
	jandy.emulated_devices.emplace_back(Devices::JandyEmulatedDeviceTypes::IAQ,
		Devices::JandyDeviceType(Devices::JandyDeviceId(0x33)));

	auto settings = MakeSettings(jandy);

	Jandy::Configure(hub_locator, settings);

	BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 2U);
}

BOOST_AUTO_TEST_CASE(Configure_StaticEmulatedDevices_CoversEveryControllerTypeArm)
{
	// Drive each switch arm in Configure's static loop -- Keypad, PDA, SerialAdapter, Spaside --
	// plus the Unknown default (which logs a warning and creates no device).
	Test::HubLocatorInjector hub_locator;
	auto equipment_hub = hub_locator.Find<Kernel::EquipmentHub>();

	Jandy::Options::JandySettings jandy;
	jandy.emulated_devices.emplace_back(Devices::JandyEmulatedDeviceTypes::RS_Keypad,
		Devices::JandyDeviceType(Devices::JandyDeviceId(0x08)));
	jandy.emulated_devices.emplace_back(Devices::JandyEmulatedDeviceTypes::PDA,
		Devices::JandyDeviceType(Devices::JandyDeviceId(0x60)));
	jandy.emulated_devices.emplace_back(Devices::JandyEmulatedDeviceTypes::SerialAdapter,
		Devices::JandyDeviceType(Devices::JandyDeviceId(0x48)));
	jandy.emulated_devices.emplace_back(Devices::JandyEmulatedDeviceTypes::SpasideRemote,
		Devices::JandyDeviceType(Devices::JandyDeviceId(0x10)));
	jandy.emulated_devices.emplace_back(Devices::JandyEmulatedDeviceTypes::Unknown,
		Devices::JandyDeviceType(Devices::JandyDeviceId(0xFF)));

	auto settings = MakeSettings(jandy);

	Jandy::Configure(hub_locator, settings);

	// Four concrete types create a device; Unknown creates none.
	BOOST_CHECK_EQUAL(DeviceCount(*equipment_hub), 4U);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(JandyEquipment_UnsupportedClass_TestSuite)

// A device answers the panel at address 0x00. That is usual traffic, and not a device to report.
BOOST_AUTO_TEST_CASE(ReplyToThePanel_IsNotReportedAsUnsupported)
{
	Test::HubLocatorInjector hub_locator;
	Equipment::JandyEquipment equipment(hub_locator);

	auto log = boost::make_shared<std::ostringstream>();
	Logging::Sinks::ConsoleSinkConfig log_config;
	log_config.Stream = log;
	const auto sink = Logging::Sinks::MakeConsoleSink(log_config);
	const auto previous_level = Logging::SeverityFiltering::GetChannelFilterLevel(Logging::Channel::Equipment);
	Logging::SeverityFiltering::SetChannelFilterLevel(Logging::Channel::Equipment, Logging::Severity::Notify);
	boost::log::core::get()->add_sink(sink);

	EmitAckTo(0x00);
	sink->flush();
	const std::string after_panel = log->str();

	// A PC Dock is not supported, and is reported.
	EmitAckTo(0x58);
	sink->flush();
	const std::string after_unknown = log->str();

	boost::log::core::get()->remove_sink(sink);
	Logging::SeverityFiltering::SetChannelFilterLevel(Logging::Channel::Equipment, previous_level);

	BOOST_CHECK(!after_panel.contains("not supported"));
	BOOST_CHECK(after_unknown.contains("not supported"));
	BOOST_CHECK_EQUAL(DeviceCount(*hub_locator.Find<Kernel::EquipmentHub>()), 0u);
}

BOOST_AUTO_TEST_SUITE_END()
