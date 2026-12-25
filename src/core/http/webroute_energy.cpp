#include <charconv>
#include <chrono>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "energy/energy_service.h"
#include "http/server/make_response.h"
#include "http/server/parse_query_string.h"
#include "http/server/responses/response_405.h"
#include "http/server/responses/response_503.h"
#include "http/webroute_energy.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::HTTP
{
	namespace
	{
		constexpr int DEFAULT_DAYS = 30;

		// A real calendar date written exactly as YYYY-MM-DD.
		bool IsDate(std::string_view text)
		{
			if (text.size() != 10 || text[4] != '-' || text[7] != '-')
			{
				return false;
			}

			const auto number = [text](std::size_t offset, std::size_t length, int& out)
			{
				const char* first = text.data() + offset;
				const auto [ptr, ec] = std::from_chars(first, first + length, out);
				return ec == std::errc{} && ptr == first + length && *first != '-';
			};

			int year = 0;
			int month = 0;
			int day = 0;
			return number(0, 4, year) && number(5, 2, month) && number(8, 2, day)
				&& std::chrono::year_month_day{ std::chrono::year{ year }, std::chrono::month{ static_cast<unsigned>(month) }, std::chrono::day{ static_cast<unsigned>(day) } }.ok();
		}

		// No tariff, no cost: null rather than a misleading zero.
		nlohmann::json CostOrNull(const std::optional<double>& cost)
		{
			return cost.has_value() ? nlohmann::json(cost.value()) : nlohmann::json(nullptr);
		}
	}
	// unnamed namespace

	WebRoute_Energy::WebRoute_Energy(std::shared_ptr<Energy::EnergyService> service) :
		m_Service(std::move(service))
	{
	}

	HTTP::Response WebRoute_Energy::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Energy::OnRequest", std::source_location::current());

		if (HTTP::Verbs::get != req.method() && HTTP::Verbs::head != req.method())
		{
			return HTTP::Responses::Response_405(req);
		}
		if (!m_Service)
		{
			return HTTP::Responses::Response_503(req);
		}

		const std::string from = HTTP::ParseQueryString(req, "from").value_or(m_Service->LocalDate(DEFAULT_DAYS - 1));
		const std::string to = HTTP::ParseQueryString(req, "to").value_or(m_Service->LocalDate());
		if (!IsDate(from) || !IsDate(to) || to < from)
		{
			return MakeErrorResponse(req, HTTP::Status::bad_request, "invalid_date_range", "from and to must be YYYY-MM-DD, with from not later than to");
		}

		nlohmann::json devices = nlohmann::json::array();
		for (const auto& device : m_Service->Devices())
		{
			devices.push_back({
				{ "key", device.key },
				{ "label", device.label },
				{ "rated_watts", device.rated_watts.has_value() ? nlohmann::json(device.rated_watts.value()) : nlohmann::json(nullptr) },
				{ "active", device.active.has_value() ? nlohmann::json(device.active.value()) : nlohmann::json(nullptr) },
			});
		}

		nlohmann::json days = nlohmann::json::array();
		for (const auto& day : m_Service->Days(from, to))
		{
			nlohmann::json day_devices = nlohmann::json::array();
			for (const auto& device : day.devices)
			{
				day_devices.push_back({
					{ "key", device.key },
					{ "label", device.label },
					{ "kwh", device.kwh },
					{ "cost", CostOrNull(device.cost) },
					{ "runtime_seconds", device.runtime_seconds },
				});
			}
			days.push_back({
				{ "date", day.date },
				{ "kwh", day.kwh },
				{ "cost", CostOrNull(day.cost) },
				{ "observed_seconds", day.observed_seconds },
				{ "complete", day.complete },
				{ "devices", std::move(day_devices) },
			});
		}

		const auto live = m_Service->Live();
		const nlohmann::json body = {
			{ "enabled", live.enabled },
			{ "stored", live.stored },
			{ "currency", live.currency },
			{ "estimated_watts", live.estimated_watts },
			{ "total_kwh", live.total_kwh },
			{ "total_cost", CostOrNull(live.total_cost) },
			{ "today", m_Service->LocalDate() },
			{ "from", from },
			{ "to", to },
			{ "devices", std::move(devices) },
			{ "days", std::move(days) },
		};
		return MakeJsonResponse(req, HTTP::Status::ok, body.dump());
	}

}
// namespace AqualinkAutomate::HTTP
