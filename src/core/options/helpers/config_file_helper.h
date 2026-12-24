#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>

namespace AqualinkAutomate::Options
{

	using ConfigFileEntries = std::vector<std::pair<std::string, std::string>>;

	/// Parse an INI-style config file into key-value pairs, in file order. Logs a
	/// warning for each malformed line.
	ConfigFileEntries Helper_ReadConfigFile(const std::filesystem::path& path);

	/// Store the entries below the values that are already in `vm`. An unknown option
	/// is a warning that names `source`; a value of the wrong type throws
	/// boost::program_options::error.
	void Helper_StoreConfigFileEntries(const ConfigFileEntries& entries, const boost::program_options::options_description& desc, boost::program_options::variables_map& vm, std::string_view source);

}
// namespace AqualinkAutomate::Options
