#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <tuple>

#include <boost/regex.hpp>
#include <boost/system/error_code.hpp>

#include "errors/string_conversion_errors.h"
#include "kernel/temperature.h"

using namespace AqualinkAutomate::ErrorCodes;

namespace AqualinkAutomate::Utility
{

	class TemperatureStringConverter
	{
		static const std::string REGEX_PATTERN;
		static const boost::regex REGEX_PARSER;

		static const uint8_t MAXIMUM_STRING_LENGTH = 16;
		static const uint8_t MINIMUM_STRING_LENGTH = 7;

	public:
		TemperatureStringConverter() noexcept;
		explicit TemperatureStringConverter(const std::string& temperature_string) noexcept;

		TemperatureStringConverter& operator=(const std::string& temperature_string) noexcept;

		std::expected<Kernel::Temperature, boost::system::error_code> operator()() const noexcept;
		std::expected<std::string, boost::system::error_code> TemperatureArea() const noexcept;

		// The unit that the text shows, or nullopt if the text is not a temperature.
		std::optional<Kernel::TemperatureUnits> Units() const noexcept;

	private:
		void ConvertStringToTemperature(const std::string& temperature_string) noexcept;
		std::tuple<std::optional<std::string>, std::optional<std::string>, std::optional<std::string>> ValidateAndExtractData(const std::string& temperature_string) const noexcept;

	private:
		Kernel::Temperature m_Temperature{ Kernel::Temperature::ConvertToTemperatureInCelsius(0) };
		std::string m_TemperatureArea;
		Kernel::TemperatureUnits m_Units{ Kernel::TemperatureUnits::Celsius };

		std::optional<ErrorCodes::StringConversion_ErrorCodes> m_ErrorOccurred{ std::nullopt };
	};

}
// namespace AqualinkAutomate::Utility
