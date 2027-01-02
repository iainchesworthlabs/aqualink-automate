#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace HeaterBridge::Trace
{

	enum class Zone : uint8_t
	{
		ReceiveLastByte,	// From the interrupt of the last byte until the loop has the frame.
		BuildReply,
		ReplyGap,			// From the last byte received to the first byte sent: the panel waits for this.
		UsbReply,
		Control,
		WriteState,
		WebRequest,
		SaveSettings,
		BenchExchange,
		Stress,
		COUNT,
	};

	enum class Track : uint8_t
	{
		Bus = 1,
		Usb = 2,
		Control = 3,
		Web = 4,
		Bench = 5,
		Stress = 6,
		Keeper = 7,
	};

	// The Tracy client does not fit on this chip, so the board keeps the last zones itself and gives
	// them in the Chrome trace format. Tracy's own import tool turns that into a Tracy file.
	void Enable(bool is_on);
	void Add(Zone zone, Track track, uint64_t start_us, uint64_t end_us);

	class ScopedZone
	{
	public:
		ScopedZone(Zone zone, Track track);
		~ScopedZone();
		ScopedZone(const ScopedZone&) = delete;
		ScopedZone& operator=(const ScopedZone&) = delete;

	private:
		Zone m_Zone;
		Track m_Track;
		uint64_t m_StartUs;
	};

	// Writes the trace in parts. Recording stops from the first part until Finish().
	class Exporter
	{
	public:
		Exporter();
		~Exporter();
		Exporter(const Exporter&) = delete;
		Exporter& operator=(const Exporter&) = delete;

		// Returns the size of the next part, or zero at the end.
		std::size_t Next(std::span<char> buffer);

	private:
		bool m_WasOn;
		std::size_t m_Index{ 0 };
		std::size_t m_Count{ 0 };
		std::size_t m_First{ 0 };
		int m_Header{ 0 };
	};

}
// namespace HeaterBridge::Trace
