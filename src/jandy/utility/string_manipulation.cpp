#include <algorithm>
#include <cctype>
#include <ranges>

#include "utility/string_manipulation.h"

namespace AqualinkAutomate::Utility
{

	std::string TrimWhitespace(std::string_view string)
	{
		auto start = std::ranges::find_if_not(string, [](unsigned char c) { return std::isspace(c); });
		auto end = std::ranges::find_if_not(std::ranges::reverse_view(string), [](unsigned char c) { return std::isspace(c); }).base();

		return (start >= end ? std::string("") : std::string(start, end));
	}

}
// namespace AqualinkAutomate::Utility
