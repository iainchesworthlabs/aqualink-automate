#include "trace.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>

#include "shared_state.h"

namespace HeaterBridge::Trace
{

	namespace
	{
		struct Record
		{
			uint64_t start_us;
			uint32_t duration_us;
			Zone zone;
			Track track;
		};

		constexpr std::array<const char*, static_cast<std::size_t>(Zone::COUNT)> ZONE_NAMES
		{
			"Receive last byte", "Build reply", "Reply gap", "USB reply", "Control", "Write state",
			"Web request", "Save settings", "Bench exchange", "Stress",
		};

		struct TrackName
		{
			Track track;
			const char* name;
		};

		constexpr std::array<TrackName, 7> TRACK_NAMES
		{ {
			{ Track::Bus, "Bus (real time)" },
			{ Track::Usb, "USB bridge" },
			{ Track::Control, "Control" },
			{ Track::Web, "Web server" },
			{ Track::Bench, "Bench panel" },
			{ Track::Stress, "Stress" },
			{ Track::Keeper, "Keeper" },
		} };

		constexpr std::size_t CAPACITY{ 1'500 };

		std::array<Record, CAPACITY> records{};
		std::atomic<uint32_t> next_record{ 0 };
		std::atomic<bool> is_on{ true };
	}

	void Enable(bool on)
	{
		is_on.store(on, std::memory_order_relaxed);
	}

	void Add(Zone zone, Track track, uint64_t start_us, uint64_t end_us)
	{
		if (is_on.load(std::memory_order_relaxed))
		{
			const auto index = next_record.fetch_add(1, std::memory_order_relaxed) % CAPACITY;
			records[index] = { start_us, static_cast<uint32_t>(end_us - start_us), zone, track };
		}
	}

	ScopedZone::ScopedZone(Zone zone, Track track) :
		m_Zone(zone),
		m_Track(track),
		m_StartUs(NowUs())
	{
	}

	ScopedZone::~ScopedZone()
	{
		Add(m_Zone, m_Track, m_StartUs, NowUs());
	}

	Exporter::Exporter() :
		m_WasOn(is_on.exchange(false))
	{
		const std::size_t total = next_record.load();
		m_Count = std::min(total, CAPACITY);
		m_First = total - m_Count;
	}

	Exporter::~Exporter()
	{
		is_on.store(m_WasOn);
	}

	std::size_t Exporter::Next(std::span<char> buffer)
	{
		std::size_t size = 0;
		const auto add = [&](const char* format, auto... values)
		{
			const int written = std::snprintf(buffer.data() + size, buffer.size() - size, format, values...);
			const bool fits = (0 < written) && (static_cast<std::size_t>(written) < (buffer.size() - size));
			size += fits ? static_cast<std::size_t>(written) : 0;
			return fits;
		};

		// Header lines first, one for each track, then the zones, then the closing bracket.
		const int track_count = static_cast<int>(TRACK_NAMES.size());
		while (m_Header < track_count)
		{
			const auto& track = TRACK_NAMES[static_cast<std::size_t>(m_Header)];
			if (!add("%s{\"ph\":\"M\",\"name\":\"thread_name\",\"pid\":1,\"tid\":%u,\"args\":{\"name\":\"%s\"}}",
				(0 == m_Header) ? "{\"traceEvents\":[" : ",\n", static_cast<unsigned>(track.track), track.name))
			{
				return size;
			}
			++m_Header;
		}

		while (m_Index < m_Count)
		{
			const auto& record = records[(m_First + m_Index) % CAPACITY];
			if (!add(",\n{\"ph\":\"X\",\"name\":\"%s\",\"pid\":1,\"tid\":%u,\"ts\":%llu,\"dur\":%lu}",
				ZONE_NAMES[static_cast<std::size_t>(record.zone)], static_cast<unsigned>(record.track),
				static_cast<unsigned long long>(record.start_us), static_cast<unsigned long>(record.duration_us)))
			{
				return size;
			}
			++m_Index;
		}

		if ((track_count == m_Header) && add("\n]}\n"))
		{
			++m_Header;
		}
		return size;
	}

}
// namespace HeaterBridge::Trace
