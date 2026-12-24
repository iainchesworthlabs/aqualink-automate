#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "http/server/server_types.h"

namespace AqualinkAutomate::HTTP
{

    std::expected<std::string, bool> ParseQueryString(const Request& req, const std::string& query_parameter);

    // Every value of a parameter that can be repeated (?key=a&key=b), in order.
    std::vector<std::string> ParseQueryStrings(const Request& req, const std::string& query_parameter);

    // The parameter as a whole decimal integer, or std::nullopt when it is absent or is not one.
    std::optional<std::int64_t> ParseQueryInt64(const Request& req, const std::string& query_parameter);

}
// namespace AqualinkAutomate::HTTP
