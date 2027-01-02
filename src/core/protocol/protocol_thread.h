#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <boost/asio/any_io_executor.hpp>
#include <boost/circular_buffer.hpp>
#include <boost/signals2.hpp>
#include <boost/system/error_code.hpp>

#include "interfaces/message_arrival.h"
#include "kernel/statistics_hub.h"
#include "profiling/types/profiling_types.h"
#include "protocol/protocol_handler_constants.h"
#include "protocol/protocol_handler_types.h"
#include "protocol/protocol_message_types.h"
#include "utility/callback_timer.h"
#include "utility/thread_checker.h"

namespace AqualinkAutomate::Protocol
{

	class ProtocolTask
	{
	public:
		// single_read_per_poll bounds the read loop to ONE serial chunk per Poll()
		// for capture replay (see --replay-filename).  StartReplay() owns the pacing
		// (it polls at a fixed period); this bound just
		// stops a single Poll() from slurping the whole capture in one frame, which
		// would defeat pacing AND overflow the circular buffer (nothing is parsed
		// between back-to-back reads).  False (the default) drains everything
		// available each Poll() — correct for real ports (which self-pace via
		// would_block as the OS buffer empties) and for tests.
		ProtocolTask(std::shared_ptr<Serial::SerialPort> serial_port,
					 std::shared_ptr<Kernel::StatisticsHub> statistics_hub,
					 bool single_read_per_poll = false);
		~ProtocolTask();

		ProtocolTask(const ProtocolTask&) = delete;
		ProtocolTask& operator=(const ProtocolTask&) = delete;
		ProtocolTask(ProtocolTask&&) = delete;
		ProtocolTask& operator=(ProtocolTask&&) = delete;

		/// Read and handle data whenever it arrives, until the port closes or this object is
		/// destroyed.  Call it again after the port has been reopened.
		void StartReading(const boost::asio::any_io_executor& executor);

		/// Poll the port at a fixed period.  For a capture file, which always has data ready.
		void StartReplay(const boost::asio::any_io_executor& executor, std::chrono::steady_clock::duration period);

		/// Send what is waiting, then read and handle the data that has already arrived.
		/// Returns true if work was performed (messages parsed or bytes written).
		[[nodiscard]] bool Poll();

		/// Handle bytes that arrived from the bus: decode every complete message, pass each
		/// one to its handlers, and send the replies they queue.  Poll() does the same with
		/// the bytes it reads from the port.  Returns true if work was performed.
		bool Receive(std::span<const uint8_t> bytes);

		/// How long the controller waits for a reply.
		enum class ReplyTime
		{
			Short,	///< It soon polls the next address: a reply that is not ready in REPLY_TIME_LIMIT is dropped.
			Long	///< It waits for this answer, for example for a number that it asked for.
		};

		/// From the last byte of a message to the reply.  The controller waits for approximately
		/// 50 ms, and a network link uses a part of that in each direction.
		static constexpr std::chrono::milliseconds REPLY_TIME_LIMIT{ 20 };

		/// Send a message.  A reply queued by a message handler is sent once every message
		/// already received has been handled; any other message is sent straight away.  Bytes
		/// that the port does not accept are sent a few milliseconds later, or by the next Poll().
		///
		/// A reply is dropped if another message arrived after the one it answers.  The
		/// controller has stopped waiting by then, and takes whatever it hears next as the
		/// answer of the address it is polling now.  For the same reason, a reply with a Short time
		/// is dropped if the computer stopped the app for a moment while it handled the message.
		void EnqueueWrite(std::vector<uint8_t> buffer, ReplyTime reply_time = ReplyTime::Short);

		template<typename MESSAGE_PUBLISHER>
		void ConnectWriteSignal(ReplyTime reply_time = ReplyTime::Short)
		{
			if (auto publisher = MESSAGE_PUBLISHER::GetPublisher())
			{
				m_WriteSignalConnections.push_back(publisher->connect(
					[this, reply_time](typename MESSAGE_PUBLISHER::PublisherRef payload)
					{
						std::vector<uint8_t> buffer;
						if (payload.get().Serialize(buffer) && !buffer.empty())
						{
							EnqueueWrite(std::move(buffer), reply_time);
						}
					}
				));
			}
		}

	private:
		// One read that waits for data.  It holds its own buffer, because the operating system
		// can still write there after this object is gone.
		struct PendingRead;

		void WaitForData();
		void OnDataArrived(const boost::system::error_code& ec, std::size_t bytes_read);

		/// Returns the number of bytes written.
		std::size_t DrainWrites();
		void DrainReads();
		void AppendReceivedBytes(std::span<const uint8_t> bytes);
		/// Returns the number of messages parsed.
		std::size_t ProcessReceivedBytes();
		void SampleMetrics(std::size_t messages_parsed) const;
		// Forget partial frames and unsent replies once the port has closed.  A reply is
		// only valid straight after the message it answers: sent after a reconnect it
		// would reach the bus out of turn.
		void DiscardBuffersIfClosed();
		std::size_t ProcessMessages(ReadOps_SerialBufferType& circular_buffer);

		// Remove the arrival times of bytes that left the front of the buffer. If a message
		// starts at message_start in those bytes, this gives its times.
		std::optional<Interfaces::MessageArrival> TakeArrival(std::size_t bytes_consumed, std::optional<std::size_t> message_start);

		// When the work on a message started. CpuTime has no value where the system cannot measure it.
		struct ProcessingStart
		{
			std::chrono::steady_clock::time_point Time;
			std::optional<std::chrono::microseconds> CpuTime;
		};

		// Success-branch body of the ProcessMessages loop: dispatch a decoded
		// message to its handlers (behind an exception barrier) and record the
		// per-message processing latency.
		void HandleParsedMessage(const ProtocolMessagePtr& message,
								 const ProcessingStart& start,
								 const Types::ProfilerTypePtr& profiler) const;

		// Error-branch body of the ProcessMessages loop.  Dispatches the error
		// and applies the consume-or-defer invariant.  Returns true if the loop
		// should CONTINUE parsing (forward progress on a keep-processing code),
		// false if it should BREAK (need more data or a contract violation).
		[[nodiscard]] bool HandleGenerationError(const ProtocolErrorCode& error,
												 const ReadOps_SerialBufferType& circular_buffer,
												 std::size_t size_before) const;

	private:
		std::shared_ptr<Serial::SerialPort> m_SerialPort;
		std::shared_ptr<Kernel::StatisticsHub> m_StatisticsHub;

		struct QueuedWrite
		{
			std::vector<uint8_t> buffer;
			// For a reply: when the message that it answers arrived.
			std::optional<std::chrono::steady_clock::time_point> answers_message_of;
		};
		std::deque<QueuedWrite> m_WriteQueue;

		ReadOps_SerialBufferType m_SerialBuffer;

		// The bytes in m_SerialBuffer, grouped by the time of the read that they came in.
		struct ReceivedBytes
		{
			std::size_t count;
			std::chrono::steady_clock::time_point at;
		};
		std::deque<ReceivedBytes> m_Arrivals;
		std::optional<std::chrono::steady_clock::time_point> m_PreviousMessageEnd;

		std::array<uint8_t, Constants::SERIAL_READ_CHUNK_SIZE> m_ReadBuffer{};
		std::size_t m_WriteOffset{0};

		// True while received messages are being passed to their handlers.
		bool m_IsDispatching{ false };

		// When the message that is handled now arrived.
		std::optional<std::chrono::steady_clock::time_point> m_HandledMessageArrival;

		// True while handling a message that a later one has already followed.
		bool m_IsReplyTooLate{ false };

		std::shared_ptr<PendingRead> m_PendingRead;
		std::optional<Utility::CallbackTimer> m_WriteRetryTimer;
		std::optional<Utility::CallbackTimer> m_ReplayTimer;

		// Set while reads are failing, so a persistent condition (such as the end of a
		// replay file) is logged once rather than on every poll.
		bool m_ReadFailureLogged{ false };

		// When true, read at most one serial chunk per Poll() (see constructor).
		bool m_SingleReadPerPoll;

		Utility::ThreadChecker m_ThreadChecker;

		std::vector<boost::signals2::scoped_connection> m_WriteSignalConnections;
	};

}
// namespace AqualinkAutomate::Protocol
