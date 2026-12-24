#include <charconv>
#include <format>
#include <system_error>

#include <boost/url.hpp>

#include "http/server/parse_query_string.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::HTTP
{

    std::expected<std::string, bool> ParseQueryString(const Request& req, const std::string& query_parameter)
    {
        if (auto url = boost::urls::parse_origin_form(req.target()); url.has_error())
        {
            LogDebug(Channel::Web, std::format("URL was malformed and could not be parsed; error was -> {}", url.error().message()));
        }
        else if (auto pv = url->params(); !pv.contains(query_parameter, boost::urls::ignore_case) || pv.end() == pv.find(query_parameter, boost::urls::ignore_case))
        {
            LogDebug(Channel::Web, "URL was malformed and was missing expected query parameters");
        }
        else
        {
            return (*pv.find(query_parameter, boost::urls::ignore_case)).value;
        }

        return std::unexpected(false);
    }

    std::vector<std::string> ParseQueryStrings(const Request& req, const std::string& query_parameter)
    {
        std::vector<std::string> values;
        if (const auto url = boost::urls::parse_origin_form(req.target()); url.has_value())
        {
            for (const auto& param : url->params())
            {
                if (boost::urls::grammar::ci_is_equal(param.key, query_parameter))
                {
                    values.push_back(param.value);
                }
            }
        }
        return values;
    }

    std::optional<std::int64_t> ParseQueryInt64(const Request& req, const std::string& query_parameter)
    {
        const auto value = ParseQueryString(req, query_parameter);
        if (!value.has_value())
        {
            return std::nullopt;
        }

        const std::string& text = value.value();
        std::int64_t result = 0;
        const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), result);
        if (ec != std::errc{} || ptr != text.data() + text.size())
        {
            return std::nullopt;
        }
        return result;
    }

}
// namespace AqualinkAutomate::HTTP
