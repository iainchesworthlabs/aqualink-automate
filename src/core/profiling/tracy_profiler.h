#pragma once

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <string_view>

#include "interfaces/iprofiler.h"
#include "profiling/profiling_units/domain.h"
#include "profiling/profiling_units/tracy_frame.h"
#include "profiling/profiling_units/tracy_zone.h"

namespace AqualinkAutomate::Profiling
{

	class Tracy_Profiler : public Interfaces::IProfiler
	{
	public:
		void StartProfiling() override;
		void StopProfiling() override;
		void Resume() override;
		void Pause() override;

	public:
		ZonePtr CreateZone(FramePtr frame, const std::string& name) const override;

	public:
		void Message(std::string_view text) const override;
		void Message(std::string_view text, uint32_t colour) const override;
		void PlotValue(std::string_view name, int64_t value) override;
		void PlotValue(std::string_view name, double value) override;
		// SetThreadName() is not overridden: on Linux, Tracy would also change the name of the
		// process, because the main loop runs on the first thread.
		void AppInfo(std::string_view text) const override;
		void EmitFrameMark(const char* name) const override;

	private:
		// Tracy holds raw pointers to plot/frame name buffers for the program lifetime, so
		// each unique name is cached once and the stable pointer is reused. The application
		// runs on a single-threaded cooperative loop, so no synchronisation is required.
		using NameCache = std::set<std::string, std::less<>>;
		static const char* GetOrCacheName(NameCache& cache, std::string_view name);

	private:
		NameCache m_PlotNameCache;
		mutable NameCache m_FrameNameCache;
	};

}
// namespace AqualinkAutomate::Profiling
