#pragma once

#include <nlohmann/json.hpp>

namespace AqualinkAutomate::Interfaces
{

	class IDescribable
	{
	public:
		virtual ~IDescribable() = default;
		// Null if the app is not sure that the device is there.
		virtual nlohmann::json DescribeDiagnostics() const = 0;
	};

}
// namespace AqualinkAutomate::Interfaces
