#include <tracy/Tracy.hpp>
#include <tracy/TracyC.h>

#include "logging/logging.h"
#include "profiling/tracy_profiler.h"
#include "profiling/tracy_session.h"
#include "profiling/profiling_units/tracy_zone.h"
#include "profiling/types/profiling_types.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Profiling
{

	void Tracy_Profiler::StartProfiling()
	{
		TracySession::Start();

		LogWarning(Channel::Profiling, "Tracy is on. A profiler can connect to it without a password and can read data of the app. Turn it off after use");
	}

	void Tracy_Profiler::StopProfiling()
	{
		TracySession::Stop();

		LogInfo(Channel::Profiling, "Tracy is off");
	}

	void Tracy_Profiler::Resume()
	{
		StartProfiling();
	}

	void Tracy_Profiler::Pause()
	{
		StopProfiling();
	}

	ZonePtr Tracy_Profiler::CreateZone(FramePtr frame, const std::string& name) const
	{
		return std::make_unique<TracyZone>(name);
	}

	void Tracy_Profiler::Message(std::string_view text) const
	{
		if (const TracySession::Use tracy_use; tracy_use)
		{
			TracyMessage(text.data(), text.size());
		}
	}

	void Tracy_Profiler::Message(std::string_view text, uint32_t colour) const
	{
		if (const TracySession::Use tracy_use; tracy_use)
		{
			TracyMessageC(text.data(), text.size(), colour);
		}
	}

	void Tracy_Profiler::PlotValue(std::string_view name, int64_t value)
	{
		if (const TracySession::Use tracy_use; tracy_use)
		{
			const char* name_ptr = GetOrCacheName(m_PlotNameCache, name);
			TracyPlot(name_ptr, value);
		}
	}

	void Tracy_Profiler::PlotValue(std::string_view name, double value)
	{
		if (const TracySession::Use tracy_use; tracy_use)
		{
			const char* name_ptr = GetOrCacheName(m_PlotNameCache, name);
			TracyPlot(name_ptr, value);
		}
	}

	void Tracy_Profiler::AppInfo(std::string_view text) const
	{
		if (const TracySession::Use tracy_use; tracy_use)
		{
			TracyAppInfo(text.data(), text.size());
		}
	}

	void Tracy_Profiler::EmitFrameMark(const char* name) const
	{
		if (const TracySession::Use tracy_use; tracy_use)
		{
			const char* name_ptr = GetOrCacheName(m_FrameNameCache, name);
			FrameMarkNamed(name_ptr);
		}
	}

	const char* Tracy_Profiler::GetOrCacheName(NameCache& cache, std::string_view name) // static
	{
		auto it = cache.find(name);

		if (it == cache.end())
		{
			it = cache.emplace(name).first;
		}

		return it->c_str();
	}

}
// namespace AqualinkAutomate::Profiling
