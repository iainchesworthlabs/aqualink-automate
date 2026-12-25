#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "simulator/simulated_onetouch.h"
#include "simulator/simulated_pool.h"

namespace AqualinkAutomate::Simulator
{

	/// A simulated AquaLink RS-8 Combo controller, as the application sees it on the RS-485 bus.
	///
	/// The controller speaks first.  It sends one message, waits for the answer, and then sends
	/// the next.  The equipment on its bus is:
	///   - a OneTouch at 0x41 and a Serial Adapter at 0x48, which the application is;
	///   - an AqualinkTouch at 0x33 and a salt chlorinator at 0x50, which are simulated too, so
	///     their answers are part of what the application receives.
	///
	/// This class has no timers and no input or output.  The caller asks for the next message
	/// and hands over each answer.
	class SimulatedPanel
	{
	public:
		using Clock = std::chrono::steady_clock;
		using LocalTimeSource = std::function<std::tm()>;

		explicit SimulatedPanel(LocalTimeSource local_time);

		/// The bytes that go over the bus next.
		std::vector<std::uint8_t> NextMessage(Clock::time_point now);

		/// Hand over bytes that the application sent.
		void OnReply(std::span<const std::uint8_t> bytes, Clock::time_point now);

		/// Whether the application works through the menus.  A caller can then ask for messages
		/// faster than the real bus carries them.
		bool IsBusy(Clock::time_point now) const;

		SimulatedPool& Pool();

	private:
		// An address that the application can answer for.
		struct Panel
		{
			std::uint8_t Address{ 0x00 };
			bool IsPresent{ false };
			int MissedAnswers{ 0 };
		};

		std::vector<std::uint8_t> Send(Panel& panel, const Frame& frame);
		void NoteMissedAnswer();
		void OnAck(std::uint8_t type, std::uint8_t command, Clock::time_point now);

		std::vector<std::uint8_t> PollOneTouch(Clock::time_point now);
		std::vector<std::uint8_t> PollSerialAdapter();
		std::vector<std::uint8_t> TalkToTouchPanel(Clock::time_point now);
		std::vector<std::uint8_t> TalkToChlorinator() const;
		std::vector<std::uint8_t> ProbeAbsentEquipment();

		std::optional<Frame> AnswerAdapter(std::uint8_t type, std::uint8_t value);
		Frame DeviceState(std::uint8_t device_id) const;
		Frame MainStatus() const;
		Frame AuxStatus() const;

		LocalTimeSource m_LocalTime;
		SimulatedPool m_Pool;
		SimulatedOneTouch m_OneTouch;

		Panel m_OneTouchPanel;
		Panel m_AdapterPanel;
		Panel* m_AwaitingAnswerFrom{ nullptr };
		bool m_AwaitingKey{ false };

		std::optional<Frame> m_AdapterAnswer;
		std::optional<std::uint8_t> m_ReadySetpoint;   // the setpoint whose value comes next

		std::size_t m_Step{ 0 };
		std::size_t m_NextProbe{ 0 };
		bool m_SendAuxStatus{ false };
		std::optional<Clock::time_point> m_LastAdvance;
		std::optional<Clock::time_point> m_LastStatus;
	};

}
// namespace AqualinkAutomate::Simulator
