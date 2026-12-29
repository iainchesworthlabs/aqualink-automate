#include <algorithm>
#include <chrono>
#include <cstdint>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <boost/log/core.hpp>
#include <boost/smart_ptr/make_shared_object.hpp>
#include <boost/test/unit_test.hpp>

#include "logging/logging.h"
#include "logging/logging_severity_filter.h"
#include "logging/sinks/sink_console.h"
#include "serial/rfc2217/rfc2217_constants.h"
#include "serial/rfc2217/rfc2217_protocol_handler.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Serial::RFC2217;

namespace
{

	struct HandlerFixture
	{
		ProtocolHandler handler;

		// What the handler wants to send. Taking it means that the port sent it.
		std::vector<uint8_t> TakeControl()
		{
			const auto pending = handler.PendingControl();
			std::vector<uint8_t> bytes{ pending.begin(), pending.end() };
			handler.ControlSent(bytes.size());
			return bytes;
		}
	};

	// The warnings of the serial channel while this object exists.
	class SerialLog
	{
	public:
		SerialLog()
		{
			Logging::Sinks::ConsoleSinkConfig config;
			config.Stream = m_Text;
			m_Sink = Logging::Sinks::MakeConsoleSink(config);
			Logging::SeverityFiltering::SetChannelFilterLevel(Logging::Channel::Serial, Logging::Severity::Warning);
			boost::log::core::get()->add_sink(m_Sink);
		}

		~SerialLog()
		{
			boost::log::core::get()->remove_sink(m_Sink);
			Logging::SeverityFiltering::SetChannelFilterLevel(Logging::Channel::Serial, m_PreviousLevel);
		}

		SerialLog(const SerialLog&) = delete;
		SerialLog& operator=(const SerialLog&) = delete;

		bool Contains(const std::string& text) const
		{
			m_Sink->flush();
			return m_Text->str().contains(text);
		}

	private:
		Logging::Severity m_PreviousLevel{ Logging::SeverityFiltering::GetChannelFilterLevel(Logging::Channel::Serial) };
		boost::shared_ptr<std::ostringstream> m_Text{ boost::make_shared<std::ostringstream>() };
		decltype(Logging::Sinks::MakeConsoleSink(std::declval<Logging::Sinks::ConsoleSinkConfig>())) m_Sink;
	};

	std::vector<uint8_t> ComPort(std::vector<uint8_t> command)
	{
		std::vector<uint8_t> bytes{ Constants::IAC, Constants::SB, Constants::COM_PORT_OPTION };
		bytes.insert(bytes.end(), command.begin(), command.end());
		bytes.insert(bytes.end(), { Constants::IAC, Constants::SE });
		return bytes;
	}

	bool Contains(const std::vector<uint8_t>& bytes, const std::vector<uint8_t>& part)
	{
		return !std::ranges::search(bytes, part).empty();
	}

	std::vector<uint8_t> Filter(ProtocolHandler& handler, std::vector<uint8_t> raw)
	{
		const auto kept = handler.FilterInboundData(std::span<uint8_t>{ raw });
		raw.resize(kept);
		return raw;
	}

}
// anonymous namespace

BOOST_AUTO_TEST_SUITE(RFC2217InboundFilter_TestSuite)

// =============================================================================
// Plain data passes straight through.
// =============================================================================

BOOST_AUTO_TEST_CASE(PlainData_PassesThroughUnchanged)
{
	HandlerFixture fixture;

	const std::vector<uint8_t> expected{ 0x10, 0x02, 0x33, 0x00, 0x03 };
	const auto filtered = Filter(fixture.handler, expected);

	BOOST_CHECK_EQUAL_COLLECTIONS(filtered.begin(), filtered.end(), expected.begin(), expected.end());
}

// =============================================================================
// IAC IAC is a single escaped 0xFF data byte (0xFF is legal on the Jandy wire).
// =============================================================================

BOOST_AUTO_TEST_CASE(EscapedIAC_DecodesToSingleByte)
{
	HandlerFixture fixture;

	// 0x10 0x02 [IAC IAC -> 0xFF] 0x03
	const std::vector<uint8_t> raw{ 0x10, 0x02, Constants::IAC, Constants::IAC, 0x03 };
	const auto filtered = Filter(fixture.handler, raw);

	const std::vector<uint8_t> expected{ 0x10, 0x02, 0xFF, 0x03 };
	BOOST_CHECK_EQUAL_COLLECTIONS(filtered.begin(), filtered.end(), expected.begin(), expected.end());
}

// =============================================================================
// A bare IAC followed by a WILL/DO command consumes both bytes (no data leaks).
// =============================================================================

BOOST_AUTO_TEST_CASE(IACCommand_IsStrippedEntirely)
{
	HandlerFixture fixture;

	// 0xAA [IAC WILL COM_PORT_OPTION] 0xBB
	const std::vector<uint8_t> raw{ 0xAA, Constants::IAC, Constants::WILL, Constants::COM_PORT_OPTION, 0xBB };
	const auto filtered = Filter(fixture.handler, raw);

	const std::vector<uint8_t> expected{ 0xAA, 0xBB };
	BOOST_CHECK_EQUAL_COLLECTIONS(filtered.begin(), filtered.end(), expected.begin(), expected.end());
}

// =============================================================================
// A full subnegotiation block (IAC SB .. IAC SE) is consumed; surrounding data
// survives.
// =============================================================================

BOOST_AUTO_TEST_CASE(Subnegotiation_IsStrippedEntirely)
{
	HandlerFixture fixture;

	const std::vector<uint8_t> raw
	{
		0x01,
		Constants::IAC, Constants::SB,
		Constants::COM_PORT_OPTION, Constants::SET_BAUDRATE + Constants::SERVER_OFFSET,
		0x00, 0x00, 0x25, 0x80,           // 9600 baud, big-endian
		Constants::IAC, Constants::SE,
		0x02
	};
	const auto filtered = Filter(fixture.handler, raw);

	const std::vector<uint8_t> expected{ 0x01, 0x02 };
	BOOST_CHECK_EQUAL_COLLECTIONS(filtered.begin(), filtered.end(), expected.begin(), expected.end());
}

// =============================================================================
// An IAC byte inside a subnegotiation payload is unescaped (IAC IAC -> IAC) and
// the payload byte is retained within the consumed command, never emitted.
// =============================================================================

BOOST_AUTO_TEST_CASE(EscapedIACInsideSubnegotiation_DoesNotLeak)
{
	HandlerFixture fixture;

	const std::vector<uint8_t> raw
	{
		0x05,
		Constants::IAC, Constants::SB,
		Constants::COM_PORT_OPTION, Constants::SET_DATASIZE + Constants::SERVER_OFFSET,
		Constants::IAC, Constants::IAC,   // escaped 0xFF parameter byte
		Constants::IAC, Constants::SE,
		0x06
	};
	const auto filtered = Filter(fixture.handler, raw);

	const std::vector<uint8_t> expected{ 0x05, 0x06 };
	BOOST_CHECK_EQUAL_COLLECTIONS(filtered.begin(), filtered.end(), expected.begin(), expected.end());
}

// =============================================================================
// A subnegotiation split across two reads is decoded correctly because the
// handler retains state between calls (the real network read path delivers the
// stream in chunks).
// =============================================================================

BOOST_AUTO_TEST_CASE(Subnegotiation_SplitAcrossReads_RetainsState)
{
	HandlerFixture fixture;

	const auto chunk1 = Filter(fixture.handler,
		{ 0x07, Constants::IAC, Constants::SB, Constants::COM_PORT_OPTION });
	const auto chunk2 = Filter(fixture.handler,
		{ Constants::SET_PARITY + Constants::SERVER_OFFSET, 0x01, Constants::IAC, Constants::SE, 0x08 });

	const std::vector<uint8_t> expected1{ 0x07 };
	const std::vector<uint8_t> expected2{ 0x08 };
	BOOST_CHECK_EQUAL_COLLECTIONS(chunk1.begin(), chunk1.end(), expected1.begin(), expected1.end());
	BOOST_CHECK_EQUAL_COLLECTIONS(chunk2.begin(), chunk2.end(), expected2.begin(), expected2.end());
}

BOOST_AUTO_TEST_CASE(EscapedIAC_SplitAcrossReads_IsOneDataByte)
{
	HandlerFixture fixture;

	const auto chunk1 = Filter(fixture.handler, { 0x07, Constants::IAC });
	const auto chunk2 = Filter(fixture.handler, { Constants::IAC, 0x08 });

	const std::vector<uint8_t> expected1{ 0x07 };
	const std::vector<uint8_t> expected2{ Constants::IAC, 0x08 };
	BOOST_CHECK_EQUAL_COLLECTIONS(chunk1.begin(), chunk1.end(), expected1.begin(), expected1.end());
	BOOST_CHECK_EQUAL_COLLECTIONS(chunk2.begin(), chunk2.end(), expected2.begin(), expected2.end());
}

// =============================================================================
// FilterInboundData compacts in place: the returned length never exceeds the
// input length, and an all-control buffer yields zero data bytes.
// =============================================================================

BOOST_AUTO_TEST_CASE(AllControlBytes_YieldNoData)
{
	HandlerFixture fixture;

	const std::vector<uint8_t> raw
	{
		Constants::IAC, Constants::SB,
		Constants::COM_PORT_OPTION, Constants::SET_CONTROL + Constants::SERVER_OFFSET,
		0x00,
		Constants::IAC, Constants::SE
	};
	const auto filtered = Filter(fixture.handler, raw);

	BOOST_CHECK(filtered.empty());
}

// =============================================================================
// Negotiation
// =============================================================================

// Regression: the app sent 79 bytes at each connection before the adapter agreed. An adapter that
// is set to raw TCP puts all of them on the RS-485 bus.
BOOST_AUTO_TEST_CASE(Settings_AreNotSentBeforeTheAdapterAgrees)
{
	HandlerFixture fixture;
	fixture.handler.Initialize();
	fixture.handler.set_baud_rate(9600);
	fixture.handler.set_stop_bits(Serial::StopBits::One);

	const std::vector<uint8_t> offer{ Constants::IAC, Constants::WILL, Constants::COM_PORT_OPTION };
	BOOST_TEST(fixture.TakeControl() == offer, boost::test_tools::per_element());
	BOOST_CHECK(!fixture.handler.IsAgreed());

	(void)Filter(fixture.handler, { Constants::IAC, Constants::DO, Constants::COM_PORT_OPTION });
	BOOST_CHECK(fixture.handler.IsAgreed());
	const auto sent = fixture.TakeControl();
	BOOST_CHECK(Contains(sent, { Constants::IAC, Constants::WILL, Constants::BINARY_OPTION }));
	BOOST_CHECK(Contains(sent, { Constants::IAC, Constants::DO, Constants::BINARY_OPTION }));
	BOOST_CHECK(Contains(sent, ComPort({ Constants::SET_BAUDRATE, 0x00, 0x00, 0x25, 0x80 })));
	BOOST_CHECK(Contains(sent, ComPort({ Constants::SET_DATASIZE, 8 })));
	BOOST_CHECK(Contains(sent, ComPort({ Constants::SET_PARITY, 1 })));
	BOOST_CHECK(Contains(sent, ComPort({ Constants::SET_STOPSIZE, 1 })));
	BOOST_CHECK(Contains(sent, ComPort({ Constants::SET_CONTROL, 1 })));

	// The answer to our own offer needs no answer, or the two sides never stop.
	(void)Filter(fixture.handler, { Constants::IAC, Constants::DO, Constants::COM_PORT_OPTION, Constants::IAC, Constants::DO, Constants::BINARY_OPTION, Constants::IAC, Constants::WILL, Constants::BINARY_OPTION });
	BOOST_CHECK(fixture.TakeControl().empty());
}

// Regression: a refusal was logged as "acknowledged".
BOOST_AUTO_TEST_CASE(Refusal_IsReported)
{
	HandlerFixture fixture;
	fixture.handler.Initialize();
	(void)fixture.TakeControl();

	SerialLog log;
	(void)Filter(fixture.handler, { Constants::IAC, Constants::DONT, Constants::COM_PORT_OPTION });

	BOOST_CHECK(log.Contains("refused RFC2217"));
	BOOST_CHECK(!fixture.handler.IsAgreed());
	fixture.handler.set_baud_rate(9600);
	BOOST_CHECK(fixture.TakeControl().empty());
}

BOOST_AUTO_TEST_CASE(NoAnswer_IsReportedOnce_WhenDataArrives)
{
	using namespace std::chrono_literals;
	HandlerFixture fixture;
	fixture.handler.Initialize();
	const auto start = ProtocolHandler::Clock::now();
	std::vector<uint8_t> data{ 0x10, 0x02 };

	{
		SerialLog log;
		(void)fixture.handler.FilterInboundData(data, start + 1s);
		BOOST_CHECK(!log.Contains("does not answer about RFC2217"));
		(void)fixture.handler.FilterInboundData(data, start + 6s);
		BOOST_CHECK(log.Contains("does not answer about RFC2217"));
	}
	{
		SerialLog log;
		(void)fixture.handler.FilterInboundData(data, start + 7s);
		BOOST_CHECK(!log.Contains("does not answer about RFC2217"));
	}
}

BOOST_AUTO_TEST_CASE(UnknownOptions_AreRefused_AndKnownOnesAccepted)
{
	HandlerFixture fixture;

	(void)Filter(fixture.handler, { Constants::IAC, Constants::WILL, 1, Constants::IAC, Constants::DO, 6, Constants::IAC, Constants::DONT, 1, Constants::IAC, Constants::WILL, Constants::SUPPRESS_GO_AHEAD_OPTION });

	const std::vector<uint8_t> expected{ Constants::IAC, Constants::DONT, 1, Constants::IAC, Constants::WONT, 6, Constants::IAC, Constants::DO, Constants::SUPPRESS_GO_AHEAD_OPTION };
	BOOST_TEST(fixture.TakeControl() == expected, boost::test_tools::per_element());
}

// =============================================================================
// Settings
// =============================================================================

// Regression: any answer was logged as "acknowledged", also a different value.
BOOST_AUTO_TEST_CASE(DifferentSetting_IsReported)
{
	HandlerFixture fixture;
	fixture.handler.Initialize();
	(void)Filter(fixture.handler, { Constants::IAC, Constants::DO, Constants::COM_PORT_OPTION });

	{
		SerialLog log;
		(void)Filter(fixture.handler, ComPort({ Constants::SET_BAUDRATE + Constants::SERVER_OFFSET, 0x00, 0x00, 0x25, 0x80 }));
		// The answer about the DTR signal uses the same command as the flow control.
		(void)Filter(fixture.handler, ComPort({ Constants::SET_CONTROL + Constants::SERVER_OFFSET, 8 }));
		BOOST_CHECK(!log.Contains("did not accept"));
	}
	{
		SerialLog log;
		(void)Filter(fixture.handler, ComPort({ Constants::SET_BAUDRATE + Constants::SERVER_OFFSET, 0x00, 0x00, 0x4B, 0x00 }));
		BOOST_CHECK(log.Contains("The baud rate is 19200, but the pool controller needs 9600"));
	}
	{
		SerialLog log;
		(void)Filter(fixture.handler, ComPort({ Constants::SET_PARITY + Constants::SERVER_OFFSET, 3 }));
		BOOST_CHECK(log.Contains("The parity is even, but the pool controller needs none"));
	}
}

// Regression: the values of 1.5 and 2 stop bits were exchanged.
BOOST_AUTO_TEST_CASE(StopBits_UseTheValuesOfTheStandard)
{
	using Serial::StopBits;
	HandlerFixture fixture;
	(void)Filter(fixture.handler, { Constants::IAC, Constants::DO, Constants::COM_PORT_OPTION });

	for (const auto& [stop_bits, value] : { std::pair<StopBits, uint8_t>{ StopBits::One, 1 }, { StopBits::Two, 2 }, { StopBits::OnePointFive, 3 } })
	{
		(void)fixture.TakeControl();
		fixture.handler.set_stop_bits(stop_bits);
		BOOST_TEST(fixture.TakeControl() == ComPort({ Constants::SET_STOPSIZE, value }), boost::test_tools::per_element());
	}
}

// =============================================================================
// Notifications
// =============================================================================

// Regression: a state of 0xFF that the adapter sent as one byte hid approximately 4 KB of data.
BOOST_AUTO_TEST_CASE(StateOfFF_SentAsOneByte_DoesNotHideData)
{
	HandlerFixture fixture;

	const auto filtered = Filter(fixture.handler, { 0x10, Constants::IAC, Constants::SB, Constants::COM_PORT_OPTION, Constants::NOTIFY_MODEMSTATE + Constants::SERVER_OFFSET, 0xFF, Constants::IAC, Constants::SE, 0x02 });

	const std::vector<uint8_t> expected{ 0x10, 0x02 };
	BOOST_TEST(filtered == expected, boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(CommandWithoutEnd_HidesOnlyALittleData)
{
	HandlerFixture fixture;

	std::vector<uint8_t> raw{ Constants::IAC, Constants::SB };
	raw.resize(1000, 0x55);
	BOOST_CHECK_GT(Filter(fixture.handler, raw).size(), 700u);
}

BOOST_AUTO_TEST_CASE(SuspendAndResume_AreKept_UntilTheNextConnection)
{
	HandlerFixture fixture;
	const auto suspend = ComPort({ Constants::FLOWCONTROL_SUSPEND + Constants::SERVER_OFFSET });

	(void)Filter(fixture.handler, suspend);
	BOOST_CHECK(fixture.handler.IsSuspended());
	(void)Filter(fixture.handler, ComPort({ Constants::FLOWCONTROL_RESUME + Constants::SERVER_OFFSET }));
	BOOST_CHECK(!fixture.handler.IsSuspended());

	(void)Filter(fixture.handler, suspend);
	fixture.handler.Initialize();
	BOOST_CHECK(!fixture.handler.IsSuspended());
}

BOOST_AUTO_TEST_SUITE_END()
