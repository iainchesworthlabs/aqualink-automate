#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <unordered_set>

#include <boost/program_options/parsers.hpp>

#include "logging/logging.h"
#include "options/helpers/config_file_helper.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Options
{

	namespace
	{
		/// Trim leading and trailing whitespace from a string.
		std::string Trim(const std::string& s)
		{
			auto start = s.find_first_not_of(" \t\r\n");
			if (start == std::string::npos) return {};
			auto end = s.find_last_not_of(" \t\r\n");
			return s.substr(start, end - start + 1);
		}

		/// Build the set of option long-names that are zero-token (bool_switch).
		std::unordered_set<std::string> BuildZeroTokenSet(
			const boost::program_options::options_description& desc)
		{
			std::unordered_set<std::string> zero_token_options;
			for (const auto& opt : desc.options())
			{
				if (opt->semantic()->max_tokens() == 0)
				{
					zero_token_options.insert(opt->long_name());
				}
			}
			return zero_token_options;
		}

		/// Check if a string represents a truthy value.
		bool IsTruthy(const std::string& value)
		{
			std::string lower = value;
			std::ranges::transform(lower, lower.begin(),
				[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return lower == "true" || lower == "yes" || lower == "on" || lower == "1";
		}

		/// Convert config file entries to a synthetic argv for boost parsing.
		/// Zero-token (bool_switch) options are handled specially:
		///   truthy value -> "--key" flag
		///   falsy value  -> omitted entirely
		/// Normal options -> "--key" "value"
		std::vector<std::string> BuildSyntheticArgv(
			const ConfigFileEntries& entries,
			const std::unordered_set<std::string>& zero_token_options)
		{
			std::vector<std::string> argv;
			argv.emplace_back("config-file"); // program name placeholder

			for (const auto& [key, value] : entries)
			{
				if (zero_token_options.contains(key))
				{
					if (IsTruthy(value))
					{
						argv.push_back("--" + key);
					}
					// Falsy values: omit entirely (flag not set)
				}
				else if (value.starts_with('-'))
				{
					// As its own argument, this value would be taken for an option.
					argv.push_back("--" + key + "=" + value);
				}
				else
				{
					argv.push_back("--" + key);
					argv.push_back(value);
				}
			}

			return argv;
		}
	}
	// anonymous namespace

	ConfigFileEntries Helper_ReadConfigFile(const std::filesystem::path& path)
	{
		ConfigFileEntries entries;
		std::ifstream file(path);
		std::string line;
		int line_number = 0;

		while (std::getline(file, line))
		{
			++line_number;
			auto trimmed = Trim(line);

			// Skip blank lines and comments
			if (trimmed.empty() || trimmed[0] == '#')
			{
				continue;
			}

			auto eq_pos = trimmed.find('=');
			if (eq_pos == std::string::npos)
			{
				LogWarning(Channel::Options, std::format(
					"Config file line {}: no '=' found, skipping: {}", line_number, trimmed));
				continue;
			}

			auto key = Trim(trimmed.substr(0, eq_pos));
			auto value = Trim(trimmed.substr(eq_pos + 1));

			if (key.empty())
			{
				LogWarning(Channel::Options, std::format(
					"Config file line {}: empty key, skipping", line_number));
				continue;
			}

			entries.emplace_back(std::move(key), std::move(value));
		}

		return entries;
	}

	void Helper_StoreConfigFileEntries(const ConfigFileEntries& entries, const boost::program_options::options_description& desc, boost::program_options::variables_map& vm, std::string_view source)
	{
		// Build zero-token set from registered options
		auto zero_token_set = BuildZeroTokenSet(desc);

		// Convert to synthetic argv
		auto synthetic_argv = BuildSyntheticArgv(entries, zero_token_set);

		// Build raw argv pointers. command_line_parser takes char** (the C main()
		// signature) even though it never writes through them, so the pointers are
		// taken as std::string::data() on the mutable, locally-owned synthetic_argv
		// rather than as c_str() cast back to non-const: casting away constness to
		// satisfy the signature would be undefined behaviour the moment anything did
		// write, whereas these buffers are genuinely writable.
		std::vector<char*> raw_argv;
		raw_argv.reserve(synthetic_argv.size());
		for (auto& arg : synthetic_argv)
		{
			raw_argv.push_back(arg.data());
		}

		// Parse with allow_unregistered to catch unknown keys
		auto parsed = boost::program_options::command_line_parser(
			static_cast<int>(raw_argv.size()),
			raw_argv.data())
			.options(desc)
			.allow_unregistered()
			.run();

		// Log warnings for unrecognized options
		auto unrecognized = boost::program_options::collect_unrecognized(
			parsed.options, boost::program_options::include_positional);
		for (const auto& unknown : unrecognized)
		{
			LogWarning(Channel::Options, std::format(
				"{}: unrecognized option '{}'", source, unknown));
		}

		// Store into vm (first-write-wins: CLI values already present take precedence)
		boost::program_options::store(parsed, vm);
	}

}
// namespace AqualinkAutomate::Options
