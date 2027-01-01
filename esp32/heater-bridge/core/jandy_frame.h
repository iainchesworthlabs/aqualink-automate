#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace HeaterBridge
{

	// One frame of the Jandy RS-485 link, without the DLE/STX, checksum and DLE/ETX bytes.
	struct JandyFrame
	{
		static constexpr std::size_t MAX_DATA{ 32 };

		uint8_t destination{ 0 };
		uint8_t command{ 0 };
		std::array<uint8_t, MAX_DATA> data{};
		std::size_t data_size{ 0 };
	};

	// Bytes ready for the wire. Fixed size, so that the reply path never allocates memory.
	struct WireBytes
	{
		static constexpr std::size_t MAX_BYTES{ 2 + 2 * (JandyFrame::MAX_DATA + 3) + 2 };

		std::array<uint8_t, MAX_BYTES> bytes{};
		std::size_t size{ 0 };

		std::span<const uint8_t> View() const { return { bytes.data(), size }; }
	};

	WireBytes EncodeFrame(uint8_t destination, std::span<const uint8_t> command_and_data);

	// Takes one byte at a time. A damaged frame is dropped and counted, never passed on.
	class JandyFrameDecoder
	{
	public:
		// True when this byte completed a valid frame, which Frame() then returns.
		bool Push(uint8_t byte);

		const JandyFrame& Frame() const { return m_Frame; }
		uint32_t DamagedFrames() const { return m_DamagedFrames; }

	private:
		enum class State : uint8_t
		{
			Idle,
			Body,
		};

		void Start();
		void Append(uint8_t byte);
		bool Finish();

		State m_State{ State::Idle };
		bool m_AfterDle{ false };
		bool m_Overflow{ false };
		std::array<uint8_t, JandyFrame::MAX_DATA + 3> m_Body{};
		std::size_t m_BodySize{ 0 };
		JandyFrame m_Frame{};
		uint32_t m_DamagedFrames{ 0 };
	};

}
// namespace HeaterBridge
