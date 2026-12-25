#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "simulator/simulated_panel.h"
#include "utility/jandy_checksum.h"
#include "utility/jandy_null_handler.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Simulator;
using namespace std::chrono_literals;

namespace
{
	using Bytes = std::vector<std::uint8_t>;

	constexpr std::uint8_t MASTER{ 0x00 };
	constexpr std::uint8_t ONETOUCH{ 0x41 };
	constexpr std::uint8_t SERIAL_ADAPTER{ 0x48 };

	constexpr std::uint8_t PROBE{ 0x00 };
	constexpr std::uint8_t STATUS{ 0x02 };
	constexpr std::uint8_t ADAPTER_READY{ 0x07 };
	constexpr std::uint8_t ADAPTER_STATUS{ 0x13 };

	constexpr std::uint8_t AUX2{ 0x16 };

	// A message without its escape bytes, header and footer: destination, command and data.
	Bytes Decode(const Bytes& message)
	{
		std::array<std::uint8_t, 256> plain{};
		const auto size = Utility::JandyPacket_NullCharHandler_DeserializationToSpan(message, plain);
		BOOST_REQUIRE(size >= 7);
		return { plain.begin() + 2, plain.begin() + static_cast<std::ptrdiff_t>(size) - 3 };
	}

	Bytes Ack(std::uint8_t type, std::uint8_t command)
	{
		Bytes bytes{ 0x10, 0x02, MASTER, 0x01, type, command };
		bytes.push_back(Utility::JandyPacket_CalculateChecksum_FromRange(bytes));
		bytes.push_back(0x10);
		bytes.push_back(0x03);
		Utility::JandyPacket_NullCharHandler_Serialization(bytes);
		return bytes;
	}

	// A bus on which nothing answers until the test does.
	struct Bus
	{
		SimulatedPanel Panel{ [] { return std::tm{}; } };
		SimulatedPanel::Clock::time_point Now{};

		Bytes Next()
		{
			Now += 20ms;
			return Decode(Panel.NextMessage(Now));
		}

		// The next message to the address. Messages to other addresses get no answer.
		Bytes NextTo(std::uint8_t address)
		{
			for (int i = 0; i < 20; ++i)
			{
				if (auto message = Next(); address == message.front()) { return message; }
			}
			BOOST_FAIL("no message to the address");
			return {};
		}

		void Answer(std::uint8_t type, std::uint8_t command)
		{
			Panel.OnReply(Ack(type, command), Now);
		}
	};
}
// unnamed namespace

BOOST_AUTO_TEST_SUITE(TestSuite_SimulatedPanel)

BOOST_AUTO_TEST_CASE(Panel_PollsAnAddress_OnlyAfterItAnswersAProbe)
{
	Bus bus;
	BOOST_TEST(bus.NextTo(SERIAL_ADAPTER)[1] == PROBE);
	BOOST_TEST(bus.NextTo(SERIAL_ADAPTER)[1] == PROBE);

	bus.Answer(0x00, 0x00);
	BOOST_TEST(bus.NextTo(SERIAL_ADAPTER)[1] == STATUS);
}

BOOST_AUTO_TEST_CASE(Panel_GoesBackToProbes_WhenAnswersStop)
{
	Bus bus;
	bus.NextTo(SERIAL_ADAPTER);
	bus.Answer(0x00, 0x00);

	for (int i = 0; i < 5; ++i) { BOOST_TEST(bus.NextTo(SERIAL_ADAPTER)[1] == STATUS); }
	BOOST_TEST(bus.NextTo(SERIAL_ADAPTER)[1] == PROBE);
}

BOOST_AUTO_TEST_CASE(SerialAdapterCommand_SwitchesEquipment_AndTheNextMessageConfirmsIt)
{
	Bus bus;
	bus.NextTo(SERIAL_ADAPTER);
	bus.Answer(0x00, 0x00);
	bus.NextTo(SERIAL_ADAPTER);

	bus.Answer(0x81, AUX2);
	BOOST_TEST(bus.Panel.Pool().IsOn(Equipment::Aux2));
	BOOST_TEST(bus.Next() == (Bytes{ SERIAL_ADAPTER, ADAPTER_STATUS, 0x03, 0x00, 0x01, AUX2 }), boost::test_tools::per_element());

	bus.Answer(0x80, AUX2);
	BOOST_TEST(!bus.Panel.Pool().IsOn(Equipment::Aux2));
}

BOOST_AUTO_TEST_CASE(SerialAdapterSetpoint_NeedsTheReadyMessage)
{
	constexpr std::uint8_t POOL_SETPOINT{ 0x05 };

	Bus bus;
	bus.NextTo(SERIAL_ADAPTER);
	bus.Answer(0x00, 0x00);
	bus.NextTo(SERIAL_ADAPTER);

	bus.Answer(POOL_SETPOINT, 0x35);
	BOOST_TEST(bus.Next() == (Bytes{ SERIAL_ADAPTER, ADAPTER_READY, POOL_SETPOINT }), boost::test_tools::per_element());

	bus.Answer(0x00, 31);
	BOOST_TEST(bus.Panel.Pool().Setpoint(Equipment::PoolHeat) == 31);
	BOOST_TEST(bus.Next() == (Bytes{ SERIAL_ADAPTER, ADAPTER_STATUS, POOL_SETPOINT, 0x01, 31, 0x00 }), boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(OneTouch_ReceivesItsScreen_BeforeAKeyCounts)
{
	Bus bus;
	BOOST_TEST(bus.NextTo(ONETOUCH)[1] == PROBE);
	bus.Answer(0x80, 0x00);

	// The panel draws the start page, then polls for a key.
	std::string text;
	for (auto message = bus.NextTo(ONETOUCH); STATUS != message[1]; message = bus.NextTo(ONETOUCH))
	{
		if (0x04 == message[1]) { text.append(message.begin() + 3, message.end()); }
		bus.Answer(0x80, 0x00);
	}
	BOOST_TEST(text.contains("RS-8 Combo"));
}

BOOST_AUTO_TEST_SUITE_END()
