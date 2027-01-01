#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <source_location>
#include <span>
#include <string>
#include <typeinfo>

#include <boost/asio/buffer.hpp>
#include <boost/asio/error.hpp>
#include <boost/circular_buffer.hpp>
#include <boost/core/demangle.hpp>

#include "errors/protocol_errors.h"
#include "logging/logging.h"
#include "platform/thread_cpu_time.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "profiling/profiling.h"
#include "protocol/message_generator_registry.h"
#include "protocol/protocol_handler_constants.h"
#include "protocol/protocol_handler_read.h"
#include "protocol/protocol_thread.h"

using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Profiling;

namespace AqualinkAutomate::Protocol
{

	namespace
	{
		// A single message taking longer than this to parse + dispatch is flagged
		// as slow.  Lifted from a bare literal so the threshold has one named home.
		constexpr long long SLOW_MESSAGE_THRESHOLD_US = 2000;

		// How long to wait before the rest of a partly accepted message is offered again.
		constexpr std::chrono::milliseconds WRITE_RETRY_DELAY{ 5 };

		// A frame starts with DLE STX.  Bytes between frames (padding) do not count.
		constexpr std::array<uint8_t, 2> FRAME_START{ 0x10, 0x02 };

		std::optional<std::size_t> FindFrameStart(const ReadOps_SerialBufferType& buffer)
		{
			const auto start = std::search(buffer.begin(), buffer.end(), FRAME_START.begin(), FRAME_START.end());
			return (buffer.end() == start) ? std::nullopt : std::optional{ static_cast<std::size_t>(start - buffer.begin()) };
		}

		// The C++ type of the message, without its namespace.
		std::string TypeNameOf(const ProtocolMessagePtr& message)
		{
			const auto* signal = message.GetSignalInterface();
			if (nullptr == signal)
			{
				return "unknown message";
			}
			const auto name = boost::core::demangle(typeid(*signal).name());
			const auto last_colon = name.rfind(':');
			return (std::string::npos == last_colon) ? name : name.substr(last_colon + 1);
		}
	}

	struct ProtocolTask::PendingRead
	{
		explicit PendingRead(ProtocolTask& task) : owner(&task) {}

		ProtocolTask* owner;
		bool waiting{ false };
		std::array<uint8_t, Constants::SERIAL_READ_CHUNK_SIZE> buffer{};
	};

	ProtocolTask::ProtocolTask(std::shared_ptr<Serial::SerialPort> serial_port,
							   std::shared_ptr<Kernel::StatisticsHub> statistics_hub,
							   bool single_read_per_poll)
		: m_SerialPort(std::move(serial_port))
		, m_StatisticsHub(std::move(statistics_hub))
		, m_SerialBuffer(Constants::SERIAL_CIRCULAR_BUFFER_SIZE)
		, m_SingleReadPerPoll(single_read_per_poll)
	{
	}

	ProtocolTask::~ProtocolTask()
	{
		m_WriteSignalConnections.clear();

		if (m_PendingRead)
		{
			m_PendingRead->owner = nullptr;
		}
	}

	void ProtocolTask::StartReading(const boost::asio::any_io_executor& executor)
	{
		m_ThreadChecker.Check();

		if (!m_PendingRead)
		{
			m_PendingRead = std::make_shared<PendingRead>(*this);
			m_WriteRetryTimer.emplace(executor, [this]
				{
					DrainWrites();
					DiscardBuffersIfClosed();
				});
		}

		WaitForData();
	}

	void ProtocolTask::StartReplay(const boost::asio::any_io_executor& executor, std::chrono::steady_clock::duration period)
	{
		m_ReplayTimer.emplace(executor, [this] { (void)Poll(); });
		m_ReplayTimer->StartRepeating(period);
	}

	void ProtocolTask::WaitForData()
	{
		if (m_PendingRead->waiting || !m_SerialPort->is_open())
		{
			return;
		}

		m_PendingRead->waiting = true;
		m_SerialPort->async_read_some(boost::asio::buffer(m_PendingRead->buffer),
			[read = m_PendingRead](const boost::system::error_code& ec, std::size_t bytes_read)
			{
				if (nullptr != read->owner)
				{
					read->owner->OnDataArrived(ec, bytes_read);
				}
			});
	}

	void ProtocolTask::OnDataArrived(const boost::system::error_code& ec, std::size_t bytes_read)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ProtocolTask::OnDataArrived", std::source_location::current());

		m_ThreadChecker.Check();

		m_PendingRead->waiting = false;

		if (!ec)
		{
			AppendReceivedBytes(std::span{ m_PendingRead->buffer }.first(bytes_read));
		}

		// Poll() also reads what has arrived since, which tells it whether the bus has moved on,
		// and notices a port that has closed.
		(void)Poll();

		// Go on after a cancelled read, because the port is still usable.  A port that fails
		// closes itself, so any other error here means that it cannot wait for data.
		if (ec && (ec != boost::asio::error::operation_aborted) && m_SerialPort->is_open())
		{
			LogError(Channel::Serial, [&ec] { return std::format("Cannot wait for serial data: {}", ec.message()); });
			return;
		}

		WaitForData();
	}

	std::size_t ProtocolTask::DrainWrites()
	{
		std::size_t total_bytes_written = 0;

		while (!m_WriteQueue.empty())
		{
			const auto& [buffer, answers_message_of] = m_WriteQueue.front();

			// Never stop in the middle of a message that is already partly sent.
			if (const auto now = std::chrono::steady_clock::now(); (0 == m_WriteOffset) && answers_message_of.has_value() && ((now - *answers_message_of) >= REPLY_TIME_LIMIT))
			{
				LogInfo(Channel::Protocol, [age = now - *answers_message_of] { return std::format(
					"No reply to a message, because the reply was ready only after {} ms; the controller polls again", std::chrono::duration_cast<std::chrono::milliseconds>(age).count()); });
				m_WriteQueue.pop_front();
				continue;
			}

			auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ProtocolThread::write_some", std::source_location::current());

			std::size_t bytes_written_this_call = 0;
			bool failed = false;

			while (m_WriteOffset < buffer.size())
			{
				boost::system::error_code ec;
				const auto bytes_written = m_SerialPort->write_some(
					boost::asio::buffer(buffer.data() + m_WriteOffset, buffer.size() - m_WriteOffset), ec);

				if (ec && (ec != boost::asio::error::would_block) && (ec != boost::asio::error::try_again))
				{
					LogWarning(Channel::Serial, [&ec] { return std::format("Serial write error; dropping the message: {}", ec.message()); });
					if (m_StatisticsHub) { ++m_StatisticsHub->Serial.TransmissionFailures; }
					failed = true;
					break;
				}

				// The ports report a full send buffer as zero bytes without an error.
				if (ec || (0 == bytes_written))
				{
					break;
				}

				bytes_written_this_call += bytes_written;
				m_WriteOffset += bytes_written;
			}

			total_bytes_written += bytes_written_this_call;

			zone->Value(bytes_written_this_call);
			Factory::ProfilerFactory::Instance().Get()->PlotValue("Serial Bytes Written", static_cast<int64_t>(bytes_written_this_call));

			if (!failed && (m_WriteOffset < buffer.size()))
			{
				LogDebug(Channel::Serial, [this, &buffer] { return std::format("Write incomplete: wrote {} of {} bytes", m_WriteOffset, buffer.size()); });
				if (m_WriteRetryTimer)
				{
					m_WriteRetryTimer->StartOnce(WRITE_RETRY_DELAY);
				}
				break;
			}

			if (!failed)
			{
				LogTrace(Channel::Serial, [&buffer] { return std::format("Successfully wrote all {} bytes to serial port", buffer.size()); });
			}

			m_WriteQueue.pop_front();
			m_WriteOffset = 0;
		}

		return total_bytes_written;
	}

	void ProtocolTask::DiscardBuffersIfClosed()
	{
		if (m_SerialPort->is_open() || (m_WriteQueue.empty() && m_SerialBuffer.empty()))
		{
			return;
		}

		LogDebug(Channel::Serial, [this] { return std::format("Serial port closed; discarding {} unsent message(s) and {} unparsed byte(s)", m_WriteQueue.size(), m_SerialBuffer.size()); });

		m_WriteQueue.clear();
		m_WriteOffset = 0;
		m_SerialBuffer.clear();
		m_Arrivals.clear();
		m_PreviousMessageEnd.reset();
	}

	void ProtocolTask::DrainReads()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ProtocolThread::read_some", std::source_location::current());

		std::size_t total_bytes_read = 0;

		// Loop until no more data available — drain the OS serial buffer completely.
		for (;;)
		{
			boost::system::error_code ec;
			auto bytes_read = m_SerialPort->read_some(
				boost::asio::buffer(m_ReadBuffer.data(), m_ReadBuffer.size()), ec);

			if (ec)
			{
				if (ec == boost::asio::error::would_block || ec == boost::asio::error::try_again)
				{
					// No data available — normal for non-blocking
				}
				else if (ec == boost::asio::error::operation_aborted)
				{
					LogTrace(Channel::Serial, "Serial read cancelled (shutdown)");
				}
				else if (!m_ReadFailureLogged && m_SerialPort->is_open())  // A port that closes itself logs why.
				{
					m_ReadFailureLogged = true;
					LogWarning(Channel::Serial, [&ec] { return std::format("Serial read failed: {}", ec.message()); });
				}
				break;
			}

			if (0 == bytes_read)
			{
				break;
			}

			m_ReadFailureLogged = false;

			total_bytes_read += bytes_read;
			AppendReceivedBytes(std::span{ m_ReadBuffer }.first(bytes_read));

			// Capture-replay pacing: deliver only one chunk per Poll() so that
			// StartReplay(), which polls at a fixed period, spaces frame delivery
			// at the bus rate.  Without this bound a replayed
			// file is consumed in a single frame — defeating pacing AND overflowing
			// the circular buffer, since nothing is parsed/consumed between
			// back-to-back reads.  A real serial port self-paces (read_some reports
			// would_block once the OS buffer drains), so production leaves this off.
			if (m_SingleReadPerPoll)
			{
				break;
			}
		}

		if (total_bytes_read > 0)
		{
			zone->Value(total_bytes_read);

			auto profiler = Factory::ProfilerFactory::Instance().Get();
			profiler->PlotValue("Serial Bytes Read", static_cast<int64_t>(total_bytes_read));
			profiler->PlotValue("Serial Buffer Fill", static_cast<int64_t>(m_SerialBuffer.size()));

			LogDebug(Channel::Serial, [total_bytes_read] { return std::format("Read {} bytes from serial port", total_bytes_read); });
		}
	}

	void ProtocolTask::AppendReceivedBytes(std::span<const uint8_t> bytes)
	{
		// Bound the copy to the space that actually fits.  The circular buffer
		// would otherwise EVICT bytes from its FRONT — i.e. the in-flight packet
		// currently being assembled — to make room for the newest bytes,
		// silently corrupting a partially-buffered frame.  Instead, drop the
		// EXCESS NEW bytes (the tail of this read) and count only what is truly
		// discarded.  These dropped bytes are recoverable: a well-formed frame
		// that does not fit now is re-sent by the bus / re-read next poll once
		// the parser has drained the buffer.
		const auto space_available = m_SerialBuffer.capacity() - m_SerialBuffer.size();
		const auto accepted = bytes.first(std::min(bytes.size(), space_available));

		if (bytes.size() > space_available)
		{
			const auto bytes_discarded = bytes.size() - space_available;
			if (m_StatisticsHub) { m_StatisticsHub->MessageErrors.BufferOverflows += bytes_discarded; }
			LogWarning(Channel::Protocol, [bytes_discarded] { return std::format("Serial circular buffer full - {} new bytes dropped (in-flight packet preserved)", bytes_discarded); });
		}

		m_SerialBuffer.insert(m_SerialBuffer.end(), accepted.begin(), accepted.end());

		if (!accepted.empty())
		{
			m_Arrivals.push_back({ .count = accepted.size(), .at = std::chrono::steady_clock::now() });
		}
	}

	std::optional<Interfaces::MessageArrival> ProtocolTask::TakeArrival(std::size_t bytes_consumed, std::optional<std::size_t> message_start)
	{
		std::optional<Interfaces::MessageArrival> arrival;

		for (std::size_t position = 0; (position < bytes_consumed) && !m_Arrivals.empty();)
		{
			auto& bytes = m_Arrivals.front();
			const auto taken = std::min(bytes.count, bytes_consumed - position);

			if (arrival.has_value())
			{
				arrival->longest_gap = std::max(arrival->longest_gap, bytes.at - arrival->last_byte);
				arrival->last_byte = bytes.at;
			}
			else if (message_start.has_value() && (*message_start < (position + taken)))
			{
				arrival.emplace();
				arrival->last_byte = bytes.at;
				arrival->silence_before = bytes.at - m_PreviousMessageEnd.value_or(bytes.at);
			}

			position += taken;
			bytes.count -= taken;
			if (0 == bytes.count)
			{
				m_Arrivals.pop_front();
			}
		}

		return arrival;
	}

	std::size_t ProtocolTask::ProcessReceivedBytes()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ProtocolTask::ProcessReceivedBytes", std::source_location::current());

		if (m_SerialBuffer.empty())
		{
			return 0;
		}

		// Linearize so that packet subranges are contiguous in memory,
		// enabling zero-copy deserialization via span.
		if (!m_SerialBuffer.is_linearized())
		{
			m_SerialBuffer.linearize();
		}

		struct DispatchGuard
		{
			bool& flag;
			explicit DispatchGuard(bool& f) : flag(f) { flag = true; }
			~DispatchGuard() { flag = false; }
		} guard{ m_IsDispatching };

		return ProcessMessages(m_SerialBuffer);
	}

	bool ProtocolTask::Receive(std::span<const uint8_t> bytes)
	{
		m_ThreadChecker.Check();

		AppendReceivedBytes(bytes);
		const auto messages_parsed = ProcessReceivedBytes();
		const auto bytes_written = DrainWrites();

		DiscardBuffersIfClosed();
		SampleMetrics(messages_parsed);

		return (messages_parsed > 0) || (bytes_written > 0);
	}

	void ProtocolTask::SampleMetrics(std::size_t messages_parsed) const
	{
		auto profiler = Factory::ProfilerFactory::Instance().Get();
		profiler->PlotValue("Write Queue Depth", static_cast<int64_t>(m_WriteQueue.size()));
		profiler->PlotValue("Messages Parsed", static_cast<int64_t>(messages_parsed));

		if (m_StatisticsHub)
		{
			m_StatisticsHub->Serial.SerialWriteQueueDepth = m_WriteQueue.size();

			profiler->PlotValue("TX Failures", static_cast<int64_t>(m_StatisticsHub->Serial.TransmissionFailures));
			profiler->PlotValue("Checksum Failures", static_cast<int64_t>(m_StatisticsHub->MessageErrors.ChecksumFailures));
			profiler->PlotValue("Deserialization Failures", static_cast<int64_t>(m_StatisticsHub->MessageErrors.DeserializationFailures));
			profiler->PlotValue("Invalid Packets", static_cast<int64_t>(m_StatisticsHub->MessageErrors.InvalidPacketFormat));
			profiler->PlotValue("Generator Failures", static_cast<int64_t>(m_StatisticsHub->MessageErrors.GeneratorFailures));
			profiler->PlotValue("Overlapping Packets", static_cast<int64_t>(m_StatisticsHub->MessageErrors.OverlappingPackets));
			profiler->PlotValue("Buffer Overflows", static_cast<int64_t>(m_StatisticsHub->MessageErrors.BufferOverflows));
		}
	}

	bool ProtocolTask::Poll()
	{
		m_ThreadChecker.Check();

		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ProtocolTask::Poll", std::source_location::current());

		// Tight loop: read → process → write, so responses are sent in
		// the same call as the message that triggered them.

		// Nothing can be read or sent until the port has been reopened.
		if (!m_SerialPort->is_open())
		{
			DiscardBuffersIfClosed();
			return false;
		}

		// 1. Send what the port did not accept earlier.
		std::size_t bytes_written = DrainWrites();

		// 2. Read → Process → Write loop.
		DrainReads();

		std::size_t messages_parsed = 0;
		if (!m_SerialBuffer.empty())
		{
			messages_parsed = ProcessReceivedBytes();

			// Immediately drain any responses that were queued by message handlers.
			bytes_written += DrainWrites();
		}

		// The port may have closed during this poll, and can be reopened before the next.
		DiscardBuffersIfClosed();

		SampleMetrics(messages_parsed);

		return (messages_parsed > 0) || (bytes_written > 0);
	}

	void ProtocolTask::EnqueueWrite(std::vector<uint8_t> buffer, ReplyTime reply_time)
	{
		m_ThreadChecker.Check();

		if (m_IsReplyTooLate)
		{
			LogDebug(Channel::Protocol, [&buffer] { return std::format("Dropping a {}-byte reply; the bus has already moved on to another message", buffer.size()); });
			return;
		}

		m_WriteQueue.push_back({ .buffer = std::move(buffer), .answers_message_of = (ReplyTime::Short == reply_time) ? m_HandledMessageArrival : std::nullopt });

		if (!m_IsDispatching)
		{
			DrainWrites();
			DiscardBuffersIfClosed();
		}
	}

	void ProtocolTask::HandleParsedMessage(const ProtocolMessagePtr& message,
										   const ProcessingStart& start,
										   const Types::ProfilerTypePtr& profiler) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ProtocolTask::HandleParsedMessage", std::source_location::current());

		if (m_StatisticsHub) { ++m_StatisticsHub->Serial.MessagesReceived; }

		// Successfully parsed a message — fire the signal.
		//
		// Exception barrier: the handler fans the message out to every registered
		// device/status-processor slot via boost::signals2, and the default combiner
		// does NOT swallow exceptions.  A single throwing slot (out_of_range,
		// bad_variant_access, length_error, bad_alloc from an attacker-influenced
		// reserve, …) would otherwise propagate out of the event loop and terminate
		// the whole daemon — a remote DoS over the RS-485 / remote-serial transport.
		// Mirror the protection the HTTP router already has (routing.cpp): log,
		// count, and keep polling.  A bus frame must never be able to kill the process.
		try
		{
			ProtocolHandler_ReadOp_MessageHandler(message, m_StatisticsHub);
		}
		catch (const std::exception& ex) // NOSONAR(cpp:S1181) — boundary: poll-loop barrier; any throwing signal slot must not kill the daemon (remote-DoS over RS-485).
		{
			if (m_StatisticsHub) { ++m_StatisticsHub->MessageErrors.HandlerExceptions; }
			LogWarning(Channel::Protocol, [&ex] { return std::format(
				"Exception while dispatching a decoded message to its handlers; dropping the message and continuing: {}", ex.what()); });
		}

		const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - start.Time).count();

		if (m_StatisticsHub)
		{
			m_StatisticsHub->LatencyMetrics.MessageProcessingLatency.RecordSince(start.Time);
		}

		// Surface per-message processing latency on the profiler timeline so
		// slow handlers are visible alongside the other per-frame plots.
		profiler->PlotValue("Message Processing (us)", static_cast<int64_t>(elapsed_us));

		if (elapsed_us > SLOW_MESSAGE_THRESHOLD_US)
		{
			// Little processor time in a long time means that the machine did not run the
			// application, or that it waited for a file, and not that a handler is slow.
			const auto cpu_time = Platform::ThreadCpuTime();
			LogWarning(Channel::Protocol, [&] { return std::format("Slow message processing: took {:.2f} ms{} ({})",
				static_cast<double>(elapsed_us) / 1000.0,
				(start.CpuTime && cpu_time) ? std::format(", with {:.2f} ms of processor time", static_cast<double>((*cpu_time - *start.CpuTime).count()) / 1000.0) : "",
				TypeNameOf(message)); });
		}
	}

	bool ProtocolTask::HandleGenerationError(const ProtocolErrorCode& error,
											 const ReadOps_SerialBufferType& circular_buffer,
											 std::size_t size_before) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ProtocolTask::HandleGenerationError", std::source_location::current());

		ProtocolHandler_ReadOp_ErrorHandler(error, m_StatisticsHub);

		// "Keep processing" codes: the generator either cleaned up bad data
		// (and there may be another packet behind it) or signalled that an
		// identified-but-incomplete frame is awaiting more bytes.  Either way
		// we may continue ONLY IF the buffer actually shrank.
		const bool keep_processing =
			(error == make_error_code(ErrorCodes::Protocol_ErrorCodes::DataAvailableToProcess))
			|| (error == make_error_code(ErrorCodes::Protocol_ErrorCodes::ChecksumFailure))
			|| (error == make_error_code(ErrorCodes::Protocol_ErrorCodes::OverlappingPackets));

		if (keep_processing && (circular_buffer.size() < size_before))
		{
			// Forward progress was made — another packet may follow.
			return true;
		}

		if (keep_processing)
		{
			// Bounded recovery: the buffer did NOT shrink.  Two cases:
			//   * DataAvailableToProcess -> a generator positively claimed an
			//     incomplete frame still arriving across reads.  This is the
			//     normal partial-frame deferral; await the next read quietly.
			//   * Anything else -> a non-conforming generator returned a
			//     "keep processing" code without consuming.  Looping would
			//     hang within this frame, so break and log the contract
			//     violation so the offending generator is diagnosable.
			if (error == make_error_code(ErrorCodes::Protocol_ErrorCodes::DataAvailableToProcess))
			{
				LogTrace(Channel::Protocol, "Identified frame incomplete; awaiting more serial data");
			}
			else
			{
				LogError(Channel::Protocol, [v = error.value()] { return std::format(
					"Generator returned a keep-processing code ({}) without consuming any bytes; breaking to avoid an infinite parse loop", v); });
			}
		}

		return false;
	}

	std::size_t ProtocolTask::ProcessMessages(ReadOps_SerialBufferType& circular_buffer)
	{
		std::size_t messages_parsed = 0;

		const auto profiler = Factory::ProfilerFactory::Instance().Get();

		// Keep trying to parse messages from the buffer until we need more data
		while (!circular_buffer.empty())
		{
			auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ProtocolThread::ProcessMessages", std::source_location::current());

			const ProcessingStart processing_start{ .Time = std::chrono::steady_clock::now(), .CpuTime = Platform::ThreadCpuTime() };

			// Snapshot the buffer size BEFORE generation so we can enforce the
			// consume-or-defer invariant: a "keep processing" error code must have
			// shrunk the buffer, otherwise the loop would spin forever within one
			// frame.  See MessageGeneratorRegistry::GenerateMessage for the contract.
			const std::size_t size_before = circular_buffer.size();
			const auto message_start = FindFrameStart(circular_buffer);

			auto message = MessageGeneratorRegistry::Instance().GenerateMessage(circular_buffer);
			const auto arrival = TakeArrival(size_before - circular_buffer.size(), message ? message_start : std::nullopt);
			if (message)
			{
				++messages_parsed;
				if (arrival.has_value())
				{
					m_PreviousMessageEnd = arrival->last_byte;
				}
				if (auto* signal = message->GetSignalInterface(); nullptr != signal)
				{
					signal->Arrival(arrival);
				}
				m_IsReplyTooLate = FindFrameStart(circular_buffer).has_value();
				m_HandledMessageArrival = arrival.has_value() ? std::optional{ arrival->last_byte } : std::nullopt;
				HandleParsedMessage(*message, processing_start, profiler);
				m_HandledMessageArrival.reset();
				m_IsReplyTooLate = false;
			}
			else if (HandleGenerationError(message.error(), circular_buffer, size_before))
			{
				continue;
			}
			else
			{
				break;
			}
		}

		return messages_parsed;
	}

}
// namespace AqualinkAutomate::Protocol
