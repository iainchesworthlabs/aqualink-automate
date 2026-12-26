#include <cstddef>
#include <cstdint>
#include <vector>

#include <boost/circular_buffer.hpp>
#include <boost/test/unit_test.hpp>

#include "pentair/generator/pentair_message_generator.h"
#include "pentair/messages/pentair_message_constants.h"
#include "pentair/messages/pentair_message_ids.h"
#include "pentair/messages/pentair_message_unknown.h"
#include "pentair/messages/pump/pentair_pump_message_status.h"
#include "pentair/utility/pentair_checksum.h"

#include "errors/protocol_errors.h"

#include "kernel/data_hub.h"

#include "jandy/devices/aquarite_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/messages/jandy_message_ids.h"
#include "jandy/messages/jandy_message_probe.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Pentair;

//=============================================================================
// Pentair B1: framing + parser + 16-bit checksum + protocol detection.
//
// These tests drive the FULL decode stack via the MockReplayHarness (which now
// registers both the Jandy and Pentair generators), feeding synthetic Pentair
// frames built by PentairMessageBuilder and asserting the decoded message that
// reaches the per-message static signal — plus the buffer-level behaviour of
// the generator (checksum rejection, incomplete frames, protocol coexistence).
//=============================================================================

namespace
{
	constexpr uint8_t CONTROLLER = 0x10;     // Master.
	constexpr uint8_t PUMP_60 = 0x60;        // First VSP pump address.

	// An arbitrary CMD byte that is NOT a known PentairMessageIds value, so it
	// decodes into PentairMessage_Unknown.
	constexpr uint8_t CMD_UNRECOGNISED = 0x77;
}

BOOST_AUTO_TEST_SUITE(TestSuite_PentairMessageGenerator)

//-----------------------------------------------------------------------------
// 16-bit checksum utility: big-endian sum over the checksummed region.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Checksum_SumsAllBytes)
{
	// 0xA5 + 0x10 + 0x60 + 0x07 + 0x02 + 0x01 + 0x02 = 0x121
	const std::vector<uint8_t> region = { 0xA5, 0x10, 0x60, 0x07, 0x02, 0x01, 0x02 };
	const uint16_t checksum = Pentair::Utility::PentairPacket_CalculateChecksum_FromRange(region);
	BOOST_CHECK_EQUAL(checksum, 0x0121u);
}

//-----------------------------------------------------------------------------
// Builder + generator round-trip: a well-formed frame parses into a message
// with the correct decoded header (FROM / DEST / CMD / LEN / payload).
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Replay_ValidFrame_DecodesHeaderAndPayload)
{
	Test::MockReplayHarness harness;

	// Capture the decoded message off the static signal.
	std::shared_ptr<const Pentair::Messages::PentairMessage_Unknown> captured;
	auto connection = Pentair::Messages::PentairMessage_Unknown::GetSignal()->connect(
		[&captured](const Pentair::Messages::PentairMessage_Unknown& msg)
		{
			captured = std::make_shared<Pentair::Messages::PentairMessage_Unknown>(msg);
		});

	const std::vector<uint8_t> payload = { 0xAA, 0xBB, 0xCC };
	auto frame = Test::PentairMessageBuilder::CreateValidChecksummedFrame(
		CONTROLLER, PUMP_60, CMD_UNRECOGNISED, payload);

	harness.Replay(frame);

	connection.disconnect();

	BOOST_TEST(harness.StatisticsHub()->MessageErrors.ChecksumFailures == 0u);
	BOOST_REQUIRE(captured != nullptr);
	BOOST_CHECK_EQUAL(captured->From(), CONTROLLER);
	BOOST_CHECK_EQUAL(captured->Destination(), PUMP_60);
	BOOST_CHECK_EQUAL(captured->RawCommand(), CMD_UNRECOGNISED);
	BOOST_CHECK_EQUAL(captured->DataLength(), static_cast<uint8_t>(payload.size()));
	BOOST_REQUIRE_EQUAL(captured->Payload().size(), payload.size());
	BOOST_CHECK_EQUAL(captured->Payload()[0], 0xAA);
	BOOST_CHECK_EQUAL(captured->Payload()[1], 0xBB);
	BOOST_CHECK_EQUAL(captured->Payload()[2], 0xCC);
}

//-----------------------------------------------------------------------------
// Direct generator call: a corrupt checksum is rejected, and ENOUGH of the bad
// frame is consumed to guarantee forward progress (the 4-byte preamble incl. the
// 0xA5 SOF is dropped so the same preamble is not re-matched), while leaving the
// trailing bytes to be re-offered.  A second parse then makes progress and never
// re-emits the corrupt frame.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Generator_CorruptChecksum_IsRejected)
{
	auto frame = Test::PentairMessageBuilder::CreateValidChecksummedFrame(
		CONTROLLER, PUMP_60, CMD_UNRECOGNISED, { 0x01, 0x02 });

	// Corrupt the low checksum byte (last byte of the frame).
	frame.back() ^= 0xFF;

	boost::circular_buffer<uint8_t> buffer(256);
	for (auto b : frame) { buffer.push_back(b); }

	const std::size_t size_before = buffer.size();
	auto result = Generators::GenerateMessageFromRawData(buffer);

	BOOST_REQUIRE(!result.has_value());
	BOOST_CHECK_EQUAL(result.error().value(), static_cast<int>(ErrorCodes::Protocol_ErrorCodes::ChecksumFailure));

	// The preamble (incl. the 0xA5 SOF) was consumed so the same corrupt frame is
	// not re-matched on the next pass; this guarantees forward progress.
	BOOST_CHECK_LT(buffer.size(), size_before);
	BOOST_CHECK_EQUAL(buffer.size(), size_before - 4u); // 0xFF 0x00 0xFF 0xA5 dropped.

	// A second parse finds no Pentair preamble in the residual bytes and defers
	// (WaitingForMoreData) without re-emitting any corrupt message.
	auto result2 = Generators::GenerateMessageFromRawData(buffer);
	BOOST_REQUIRE(!result2.has_value());
	BOOST_CHECK_EQUAL(result2.error().value(), static_cast<int>(ErrorCodes::Protocol_ErrorCodes::WaitingForMoreData));
}

//-----------------------------------------------------------------------------
// Direct generator call: a VALID complete Jandy frame followed by a CORRUPT
// Pentair-preamble frame must NOT lose the leading Jandy bytes.  On checksum
// failure the generator drops only up to/including the located 0xA5 SOF, so the
// leading bytes ahead of the preamble are re-offered for the Jandy generator to
// claim instead of being discarded.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Generator_LeadingBytesBeforeCorruptPreamble_AreReOffered)
{
	// Some leading (e.g. Jandy-looking) bytes ahead of the Pentair preamble.
	const std::vector<uint8_t> leading = { 0x10, 0x02, 0x50, 0x11, 0x28, 0x9B, 0x10, 0x03 };

	auto pentair = Test::PentairMessageBuilder::CreateValidChecksummedFrame(
		CONTROLLER, PUMP_60, CMD_UNRECOGNISED, { 0x01, 0x02 });
	pentair.back() ^= 0xFF; // Corrupt the Pentair checksum.

	boost::circular_buffer<uint8_t> buffer(256);
	for (auto b : leading) { buffer.push_back(b); }
	for (auto b : pentair) { buffer.push_back(b); }

	auto result = Generators::GenerateMessageFromRawData(buffer);

	BOOST_REQUIRE(!result.has_value());
	BOOST_CHECK_EQUAL(result.error().value(), static_cast<int>(ErrorCodes::Protocol_ErrorCodes::ChecksumFailure));

	// The leading bytes must survive (only the 4-byte Pentair preamble was
	// dropped), so they can be re-offered to another protocol's generator.
	BOOST_REQUIRE_GE(buffer.size(), leading.size());
	for (std::size_t i = 0; i < leading.size(); ++i)
	{
		BOOST_CHECK_EQUAL(buffer[i], leading[i]);
	}
}

//-----------------------------------------------------------------------------
// Direct generator call: an identified-but-incomplete frame (preamble located,
// DATA/checksum not yet arrived) DEFERS with DataAvailableToProcess — NOT
// WaitingForMoreData — and leaves the buffer untouched.
//
// CONTRACT: DataAvailableToProcess is the "my frame, still arriving" signal.
// The registry must NOT treat it as "try the next generator" (which is what
// WaitingForMoreData means); otherwise the destructive Jandy generator would
// clear() the buffer and destroy this in-flight frame.  See the consume-or-defer
// contract in MessageGeneratorRegistry::GenerateMessage.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Generator_IncompleteFrame_DefersWithoutConsuming)
{
	auto frame = Test::PentairMessageBuilder::CreateValidChecksummedFrame(
		CONTROLLER, PUMP_60, CMD_UNRECOGNISED, { 0x01, 0x02, 0x03, 0x04 });

	// Deliver only the preamble + header (no DATA / checksum yet).
	boost::circular_buffer<uint8_t> buffer(256);
	for (std::size_t i = 0; i < 3 + Pentair::Messages::HEADER_LENGTH; ++i) { buffer.push_back(frame[i]); }

	const std::size_t size_before = buffer.size();
	auto result = Generators::GenerateMessageFromRawData(buffer);

	BOOST_REQUIRE(!result.has_value());
	BOOST_CHECK_EQUAL(result.error().value(), static_cast<int>(ErrorCodes::Protocol_ErrorCodes::DataAvailableToProcess));
	BOOST_CHECK_EQUAL(buffer.size(), size_before); // untouched — the frame is preserved.
}

//-----------------------------------------------------------------------------
// Direct generator call: a preamble whose header has NOT fully arrived (fewer
// than HEADER_LENGTH bytes from the SOF) also defers with DataAvailableToProcess
// rather than discarding the partial preamble.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Generator_PreambleOnlyHeaderIncomplete_Defers)
{
	auto frame = Test::PentairMessageBuilder::CreateValidChecksummedFrame(
		CONTROLLER, PUMP_60, CMD_UNRECOGNISED, { 0x01 });

	// Deliver only the 4-byte preamble (0xFF 0x00 0xFF 0xA5) — no header fields.
	boost::circular_buffer<uint8_t> buffer(256);
	for (std::size_t i = 0; i < 4; ++i) { buffer.push_back(frame[i]); }

	const std::size_t size_before = buffer.size();
	auto result = Generators::GenerateMessageFromRawData(buffer);

	BOOST_REQUIRE(!result.has_value());
	BOOST_CHECK_EQUAL(result.error().value(), static_cast<int>(ErrorCodes::Protocol_ErrorCodes::DataAvailableToProcess));
	BOOST_CHECK_EQUAL(buffer.size(), size_before); // untouched.
}

//-----------------------------------------------------------------------------
// Protocol detection: a buffer with no Pentair preamble is left untouched so
// another protocol's generator can claim it.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Generator_NoPreamble_DefersWithoutConsuming)
{
	// A Jandy-looking frame (DLE/STX ...) — no Pentair preamble.
	const std::vector<uint8_t> jandy_like = { 0x10, 0x02, 0x50, 0x11, 0x28, 0x9B, 0x10, 0x03 };

	boost::circular_buffer<uint8_t> buffer(256);
	for (auto b : jandy_like) { buffer.push_back(b); }

	const std::size_t size_before = buffer.size();
	auto result = Generators::GenerateMessageFromRawData(buffer);

	BOOST_REQUIRE(!result.has_value());
	BOOST_CHECK_EQUAL(result.error().value(), static_cast<int>(ErrorCodes::Protocol_ErrorCodes::WaitingForMoreData));
	BOOST_CHECK_EQUAL(buffer.size(), size_before); // Jandy bytes preserved.
}

//-----------------------------------------------------------------------------
// Coexistence: with BOTH generators registered (as the harness does), replaying
// two valid Pentair frames back-to-back decodes both.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Replay_TwoFrames_BothDecode)
{
	Test::MockReplayHarness harness;

	int decode_count = 0;
	auto connection = Pentair::Messages::PentairMessage_Unknown::GetSignal()->connect(
		[&decode_count](const Pentair::Messages::PentairMessage_Unknown&) { ++decode_count; });

	auto frame1 = Test::PentairMessageBuilder::CreateValidChecksummedFrame(CONTROLLER, PUMP_60, CMD_UNRECOGNISED, { 0x01 });
	auto frame2 = Test::PentairMessageBuilder::CreateValidChecksummedFrame(PUMP_60, CONTROLLER, CMD_UNRECOGNISED, { 0x02, 0x03 });

	harness.Replay(std::vector<std::vector<uint8_t>>{ frame1, frame2 });

	connection.disconnect();

	BOOST_CHECK_EQUAL(decode_count, 2);
	BOOST_TEST(harness.StatisticsHub()->MessageErrors.ChecksumFailures == 0u);
}

//-----------------------------------------------------------------------------
// REGRESSION: a large (>128-byte, i.e. larger than one serial read chunk)
// Pentair frame delivered across TWO reads must NOT be destroyed between reads.
//
// Before the consume-or-defer fix, the partial first chunk (a located-but-
// incomplete Pentair frame) returned WaitingForMoreData; the registry then fell
// through to the destructive Jandy generator, which clear()ed the whole buffer.
// The second chunk then arrived as an orphaned tail and the frame was lost.
//
// With the fix the partial chunk defers (DataAvailableToProcess), the buffer is
// preserved, and the frame decodes once the remainder arrives.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Replay_LargeFrameSplitAcrossTwoReads_Decodes)
{
	Test::MockReplayHarness harness;

	std::shared_ptr<const Pentair::Messages::PentairMessage_Unknown> captured;
	int decode_count = 0;
	auto connection = Pentair::Messages::PentairMessage_Unknown::GetSignal()->connect(
		[&captured, &decode_count](const Pentair::Messages::PentairMessage_Unknown& msg)
		{
			captured = std::make_shared<Pentair::Messages::PentairMessage_Unknown>(msg);
			++decode_count;
		});

	// A payload large enough that the framed frame exceeds the 128-byte serial
	// read chunk, forcing the wire delivery to span more than one read.
	std::vector<uint8_t> payload(200);
	for (std::size_t i = 0; i < payload.size(); ++i) { payload[i] = static_cast<uint8_t>(i & 0xFF); }

	auto frame = Test::PentairMessageBuilder::CreateValidChecksummedFrame(
		CONTROLLER, PUMP_60, CMD_UNRECOGNISED, payload);
	BOOST_REQUIRE_GT(frame.size(), 128u);

	// Split the frame across two reads at the 128-byte boundary.
	const std::size_t split = 128;
	const std::vector<uint8_t> part1(frame.begin(), frame.begin() + static_cast<std::ptrdiff_t>(split));
	const std::vector<uint8_t> part2(frame.begin() + static_cast<std::ptrdiff_t>(split), frame.end());

	// First read: only the partial frame.  It must DEFER (no decode, no error)
	// and the bytes must be preserved in the protocol task's buffer.
	harness.Replay(part1);
	BOOST_CHECK_EQUAL(decode_count, 0);
	BOOST_TEST(harness.StatisticsHub()->MessageErrors.ChecksumFailures == 0u);
	BOOST_TEST(harness.StatisticsHub()->MessageErrors.BufferOverflows == 0u);

	// Second read: the remainder arrives; the full frame now decodes.
	harness.Replay(part2);

	connection.disconnect();

	BOOST_CHECK_EQUAL(decode_count, 1);
	BOOST_REQUIRE(captured != nullptr);
	BOOST_CHECK_EQUAL(captured->From(), CONTROLLER);
	BOOST_CHECK_EQUAL(captured->Destination(), PUMP_60);
	BOOST_CHECK_EQUAL(captured->DataLength(), static_cast<uint8_t>(payload.size()));
	BOOST_REQUIRE_EQUAL(captured->Payload().size(), payload.size());
	BOOST_CHECK_EQUAL(captured->Payload().front(), payload.front());
	BOOST_CHECK_EQUAL(captured->Payload().back(), payload.back());
	BOOST_TEST(harness.StatisticsHub()->MessageErrors.ChecksumFailures == 0u);
}

//-----------------------------------------------------------------------------
// REGRESSION: a VALID Jandy frame immediately followed by a CORRUPT
// Pentair-preamble frame.  The Pentair generator (priority 0) runs first; when
// its frame fails checksum it must drop ONLY its own preamble and re-offer the
// leading bytes, so the Jandy generator still decodes the leading Jandy frame
// into real device + DataHub state.
//
// Before the fix the checksum-failure path erased the leading region too,
// silently destroying the perfectly good Jandy frame ahead of the bad Pentair
// preamble.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Replay_ValidJandyThenCorruptPentair_JandyStillDecodes)
{
	using namespace AqualinkAutomate::Devices;

	Test::MockReplayHarness harness;

	// An AquaRite device so the leading Jandy frame decodes into observable state.
	constexpr uint8_t SWG_DEVICE_ID = 0x50;
	constexpr uint8_t MASTER_DEVICE_ID = 0x00;
	const uint8_t CMD_AQUARITE_PPM = static_cast<uint8_t>(AqualinkAutomate::Messages::JandyMessageIds::AQUARITE_PPM);
	constexpr uint8_t AQUARITE_STATUS_ON = 0x00;

	auto device_id = std::make_shared<JandyDeviceType>(JandyDeviceId(SWG_DEVICE_ID));
	(void)harness.AddDevice<AquariteDevice>(device_id);

	// A valid, checksummed Jandy AquaRite PPM frame (3200 PPM -> wire byte 0x20).
	constexpr uint16_t salt_ppm = 3200;
	constexpr uint8_t salt_ppm_wire = static_cast<uint8_t>(salt_ppm / 100);
	auto jandy = Test::MessageBuilder::CreateValidChecksummedMessage(
		MASTER_DEVICE_ID, CMD_AQUARITE_PPM, { salt_ppm_wire, AQUARITE_STATUS_ON });

	// A corrupt Pentair frame (valid preamble, broken checksum) right behind it.
	auto pentair = Test::PentairMessageBuilder::CreateValidChecksummedFrame(
		CONTROLLER, PUMP_60, CMD_UNRECOGNISED, { 0x03, 0x04 });
	pentair.back() ^= 0xFF;

	std::vector<uint8_t> combined;
	combined.insert(combined.end(), jandy.begin(), jandy.end());
	combined.insert(combined.end(), pentair.begin(), pentair.end());

	harness.Replay(combined);

	// Exactly one checksum failure (the Pentair frame) ...
	BOOST_TEST(harness.StatisticsHub()->MessageErrors.ChecksumFailures == 1u);

	// ... and the leading Jandy frame was re-offered and DECODED into the DataHub
	// rather than being destroyed alongside the bad Pentair preamble.
	BOOST_CHECK_EQUAL(harness.DataHub()->SaltLevel().value(), static_cast<double>(salt_ppm));
}

//-----------------------------------------------------------------------------
// REGRESSION: the parser omitted the version byte that follows the 0xA5 SOF, so
// every frame from real equipment failed its checksum.  Unlike the tests above,
// these bytes are NOT produced by a builder in this repository, so a mistake
// shared by the parser and the builder cannot hide here.
//
// Source: a status frame posted by an IntelliFlo owner
// (https://cocoontech.com/threads/intelliflow-pump-rs485-protocol.13548/page-4),
// where it is listed from DEST onwards; the preamble, SOF and 0x00 version byte
// are restored here and are covered by the frame's own checksum (0x01D3).
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Replay_CapturedIntelliFloStatus_Decodes)
{
	Test::MockReplayHarness harness;

	std::shared_ptr<const Pentair::Messages::PentairPumpMessage_Status> captured;
	auto connection = Pentair::Messages::PentairPumpMessage_Status::GetSignal()->connect(
		[&captured](const Pentair::Messages::PentairPumpMessage_Status& msg)
		{
			captured = std::make_shared<Pentair::Messages::PentairPumpMessage_Status>(msg);
		});

	harness.Replay(std::vector<uint8_t>{
		0xFF, 0x00, 0xFF, 0xA5, 0x00, 0x10, 0x60, 0x07, 0x0F,
		0x0A, 0x00, 0x00, 0x02, 0x52, 0x08, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x09, 0x36,
		0x01, 0xD3 });

	connection.disconnect();

	BOOST_TEST(harness.StatisticsHub()->MessageErrors.ChecksumFailures == 0u);
	BOOST_REQUIRE(captured != nullptr);
	BOOST_CHECK_EQUAL(captured->From(), PUMP_60);
	BOOST_CHECK_EQUAL(captured->Destination(), CONTROLLER);
	BOOST_CHECK(captured->IsRunning());
	BOOST_CHECK_EQUAL(captured->Watts(), 594u);
	BOOST_CHECK_EQUAL(captured->RPM(), 2050u);
	BOOST_CHECK(!captured->IsRemoteControlled());
	BOOST_CHECK_EQUAL(captured->PressureCurve(), 0u);
	BOOST_CHECK_EQUAL(captured->StatusCode(), 1u);
}

//-----------------------------------------------------------------------------
// REGRESSION: a zero-length poll and a short command (both from the same public
// source or its checksum rule) must be consumed as soon as they are complete.
// With the header one byte short, LEN was read from the CMD byte, so the parser
// waited for bytes that belonged to the next frame.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Generator_ShortControllerFrames_AreConsumedWhole)
{
	const std::vector<std::vector<uint8_t>> frames = {
		{ 0xFF, 0x00, 0xFF, 0xA5, 0x00, 0x60, 0x10, 0x07, 0x00, 0x01, 0x1C },             // status poll
		{ 0xFF, 0x00, 0xFF, 0xA5, 0x00, 0x60, 0x10, 0x04, 0x01, 0xFF, 0x02, 0x19 },       // take remote control
		{ 0xFF, 0x00, 0xFF, 0xA5, 0x00, 0x60, 0x10, 0x01, 0x04, 0x03, 0x27, 0x02, 0xEE, 0x02, 0x34 }, // register write
	};

	for (const auto& frame : frames)
	{
		boost::circular_buffer<uint8_t> buffer(256);
		for (auto b : frame) { buffer.push_back(b); }

		auto result = Generators::GenerateMessageFromRawData(buffer);

		BOOST_REQUIRE(result.has_value());
		BOOST_CHECK(buffer.empty());
		BOOST_CHECK_EQUAL(result.value()->Destination(), PUMP_60);
		BOOST_CHECK_EQUAL(result.value()->From(), CONTROLLER);
		BOOST_CHECK_EQUAL(result.value()->RawCommand(), frame[7]);
	}
}

//-----------------------------------------------------------------------------
// REGRESSION: a network link can split the bytes anywhere.  When a read ended
// inside the preamble, the Jandy generator cleared those bytes and the frame was
// lost.  The first frame of the pair is a Jandy one: an incomplete Pentair
// frame behind it must not delay it, because a late reply can operate equipment.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Replay_FramesSplitAtAnyByte_AllDecode)
{
	Test::MockReplayHarness harness;

	int pentair_count = 0;
	int jandy_count = 0;
	auto pentair_connection = Pentair::Messages::PentairMessage_Unknown::GetSignal()->connect(
		[&pentair_count](const Pentair::Messages::PentairMessage_Unknown&) { ++pentair_count; });
	auto jandy_connection = AqualinkAutomate::Messages::JandyMessage_Probe::GetSignal()->connect(
		[&jandy_count](const AqualinkAutomate::Messages::JandyMessage_Probe&) { ++jandy_count; });

	const std::vector<uint8_t> jandy = { 0x10, 0x02, 0x40, 0x00, 0x52, 0x10, 0x03 };
	const auto pentair = Test::PentairMessageBuilder::CreateValidChecksummedFrame(CONTROLLER, PUMP_60, CMD_UNRECOGNISED, { 0x01 });

	std::vector<uint8_t> bytes = jandy;
	bytes.insert(bytes.end(), pentair.begin(), pentair.end());

	for (std::size_t split = jandy.size(); split < bytes.size(); ++split)
	{
		BOOST_TEST_CONTEXT("split before byte " << split)
		{
			pentair_count = 0;
			jandy_count = 0;

			const auto position = bytes.begin() + static_cast<std::ptrdiff_t>(split);
			harness.Replay(std::vector<uint8_t>(bytes.begin(), position));
			BOOST_CHECK_EQUAL(jandy_count, 1);

			harness.Replay(std::vector<uint8_t>(position, bytes.end()));
			BOOST_CHECK_EQUAL(pentair_count, 1);
			BOOST_CHECK_EQUAL(jandy_count, 1);
		}
	}

	pentair_connection.disconnect();
	jandy_connection.disconnect();
}

//-----------------------------------------------------------------------------
// Extra 0xFF bytes ahead of the preamble, and a Jandy frame after a lone 0xFF.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Generator_PartialPreamble_KeepsTheBytesUnlessTheyCanBeJandy)
{
	const auto error_of = [](const std::vector<uint8_t>& bytes)
		{
			boost::circular_buffer<uint8_t> buffer(256);
			buffer.insert(buffer.end(), bytes.begin(), bytes.end());

			const auto result = Generators::GenerateMessageFromRawData(buffer);
			BOOST_REQUIRE(!result.has_value());
			BOOST_CHECK_EQUAL(buffer.size(), bytes.size());
			return result.error();
		};

	const auto incomplete = make_error_code(ErrorCodes::Protocol_ErrorCodes::DataAvailableToProcess);
	const auto not_pentair = make_error_code(ErrorCodes::Protocol_ErrorCodes::WaitingForMoreData);

	BOOST_CHECK(incomplete == error_of({ 0xFF }));
	BOOST_CHECK(incomplete == error_of({ 0xFF, 0xFF, 0xFF, 0x00 }));
	BOOST_CHECK(incomplete == error_of({ 0xFF, 0x00, 0xFF }));

	BOOST_CHECK(not_pentair == error_of({ 0x00 }));
	BOOST_CHECK(not_pentair == error_of({ 0xFF, 0x10 }));
	BOOST_CHECK(not_pentair == error_of({ 0x10, 0x02, 0x40, 0xFF }));
}

//-----------------------------------------------------------------------------
// A Pentair frame that was cut off must not hold back the Jandy frames behind it.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Replay_JandyFrameBehindACutOffPentairFrame_DecodesAtOnce)
{
	Test::MockReplayHarness harness;

	int jandy_count = 0;
	auto connection = AqualinkAutomate::Messages::JandyMessage_Probe::GetSignal()->connect(
		[&jandy_count](const AqualinkAutomate::Messages::JandyMessage_Probe&) { ++jandy_count; });

	const auto pentair = Test::PentairMessageBuilder::CreateValidChecksummedFrame(CONTROLLER, PUMP_60, CMD_UNRECOGNISED, std::vector<uint8_t>(60, 0x55));

	harness.Replay(std::vector<uint8_t>(pentair.begin(), pentair.begin() + 20));
	harness.Replay(std::vector<uint8_t>{ 0x10, 0x02, 0x40, 0x00, 0x52, 0x10, 0x03 });
	BOOST_CHECK_EQUAL(jandy_count, 1);

	connection.disconnect();
}

//-----------------------------------------------------------------------------
// Only a complete Jandy frame with a correct checksum goes ahead of an incomplete
// Pentair frame: the same bytes can occur by chance in Pentair data.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Generator_IncompleteFrame_DefersOnlyForAValidJandyFrame)
{
	const auto error_with_leading = [](std::vector<uint8_t> bytes)
		{
			bytes.insert(bytes.end(), { 0xFF, 0x00, 0xFF, 0xA5, 0x00, 0x10 });
			boost::circular_buffer<uint8_t> buffer(256);
			buffer.insert(buffer.end(), bytes.begin(), bytes.end());

			const auto result = Generators::GenerateMessageFromRawData(buffer);
			BOOST_REQUIRE(!result.has_value());
			BOOST_CHECK_EQUAL(buffer.size(), bytes.size());
			return result.error();
		};

	const auto incomplete = make_error_code(ErrorCodes::Protocol_ErrorCodes::DataAvailableToProcess);
	const auto jandy_first = make_error_code(ErrorCodes::Protocol_ErrorCodes::WaitingForMoreData);

	BOOST_CHECK(jandy_first == error_with_leading({ 0x10, 0x02, 0x40, 0x00, 0x52, 0x10, 0x03 }));
	BOOST_CHECK(jandy_first == error_with_leading({ 0x10, 0x02, 0xFE, 0x00, 0x10, 0x00, 0x10, 0x03 }));         // the checksum is 0x10
	BOOST_CHECK(jandy_first == error_with_leading({ 0x10, 0x02, 0x41, 0x10, 0x02, 0x40, 0x00, 0x52, 0x10, 0x03 })); // behind a cut-off frame

	BOOST_CHECK(incomplete == error_with_leading({ 0x10, 0x02, 0x40, 0x00, 0x53, 0x10, 0x03 }));               // wrong checksum
	BOOST_CHECK(incomplete == error_with_leading({ 0x10, 0x02, 0x10, 0x03 }));
	BOOST_CHECK(incomplete == error_with_leading({ 0x10, 0x02, 0x40, 0x00 }));
}

BOOST_AUTO_TEST_SUITE_END()
