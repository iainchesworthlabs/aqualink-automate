#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <tuple>

#include <boost/regex.hpp>
#include <boost/system/error_code.hpp>

#include "errors/string_conversion_errors.h"
#include "kernel/auxillary_devices/auxillary_status.h"

using namespace AqualinkAutomate::Kernel;

namespace AqualinkAutomate::Utility
{

	class AuxillaryStateStringConverter
	{
		static const std::string REGEX_PATTERN;
		static const boost::regex REGEX_PARSER;

		static const uint8_t MAXIMUM_STRING_LENGTH = 16;
		static const uint8_t MINIMUM_STRING_LENGTH = 4;
		static const uint8_t MAXIMUM_LEVEL = 100;

	public:
		AuxillaryStateStringConverter() noexcept;
		explicit AuxillaryStateStringConverter(const std::string& auxillary_status_string) noexcept;
		AuxillaryStateStringConverter(const AuxillaryStateStringConverter& other) noexcept;
		AuxillaryStateStringConverter(AuxillaryStateStringConverter&& other) noexcept;

		AuxillaryStateStringConverter& operator=(const AuxillaryStateStringConverter& other) noexcept;
		AuxillaryStateStringConverter& operator=(AuxillaryStateStringConverter&& other) noexcept;
		AuxillaryStateStringConverter& operator=(const std::string& auxillary_status_string) noexcept;

		std::expected<std::string, boost::system::error_code> Label() const noexcept;
		std::expected<Kernel::AuxillaryStatuses, boost::system::error_code> State() const noexcept;

		// The level in percent, if the panel shows one in place of ON. Only a dimmer has a level.
		std::optional<uint8_t> Level() const noexcept;

	private:
		void ConvertStringToStatus(const std::string& auxillary_status_string) noexcept;
		std::tuple<std::optional<std::string>, std::optional<std::string>> ValidateAndExtractData(const std::string& auxillary_status_string) const noexcept;

		std::string m_Label;
		Kernel::AuxillaryStatuses m_State{ Kernel::AuxillaryStatuses::Unknown };
		std::optional<uint8_t> m_Level;

		std::optional<ErrorCodes::StringConversion_ErrorCodes> m_ErrorOccurred;
	};

}
// namespace AqualinkAutomate::Utility
