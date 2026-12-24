#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace AqualinkAutomate::Utility
{

	// Hash for string-keyed unordered containers.  With std::equal_to<> it lets a lookup take a
	// std::string_view or a string literal without constructing a temporary std::string.
	struct TransparentStringHash
	{
		using is_transparent = void;

		std::size_t operator()(std::string_view text) const noexcept
		{
			return std::hash<std::string_view>{}(text);
		}
	};

	template<typename VALUE_TYPE>
	using StringMap = std::unordered_map<std::string, VALUE_TYPE, TransparentStringHash, std::equal_to<>>;

	using StringSet = std::unordered_set<std::string, TransparentStringHash, std::equal_to<>>;

}
// namespace AqualinkAutomate::Utility
