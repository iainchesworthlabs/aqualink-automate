#include <boost/smart_ptr/shared_ptr.hpp>

#include "logging/sinks/sink_native.h"

//
// A browser has no system log. The console sink writes to the console of the
// developer tools, which is sufficient.
//

namespace AqualinkAutomate::Logging::Sinks
{

	boost::shared_ptr<boost::log::sinks::sink> MakeNativeSink(const NativeSinkConfig& /* config */)
	{
		return {};
	}

}
// namespace AqualinkAutomate::Logging::Sinks
