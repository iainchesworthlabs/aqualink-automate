#pragma once

#include <cstdint>
#include <expected>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>

#include "errors/options_errors.h"
#include "logging/logging_channels.h"
#include "logging/logging_severity_levels.h"
#include "options/options_option_type.h"
#include "options/validators/profiler_type_validator.h"
#include "options/validators/severity_level_validator.h"
#include "profiling/profiling.h"
#include "profiling/types/profiling_types.h"

namespace AqualinkAutomate::Options::Developer
{

	// Default directory that on-demand captures (started from the diagnostics UI
	// or REST route) are written to and served from, relative to the working
	// directory.  A packaged deployment overrides it with `--capture-directory`
	// to put captures somewhere the user can actually reach — the Home Assistant
	// add-on points it at its user-browsable app_config share.
	inline constexpr std::string_view DEFAULT_CAPTURE_DIRECTORY{ "captures" };

	struct tagDeveloperSettings
	{
		static const std::string& AreaName()
		{
			static const std::string AREA_NAME{ "Developer" };
			return AREA_NAME;
		}

		tagDeveloperSettings() = default;

		bool dev_mode_enabled{ false };
		bool decode_to_master_enabled{ false };
		std::string replay_file;
		std::string recording_file;

		// Use a simulated controller and pool in place of a serial port (developer mode only).
		bool simulated_pool{ false };
		bool UsesSimulatedPool() const { return dev_mode_enabled && simulated_pool; }

		// Where the on-demand (runtime-toggled) captures live.  NOT used by
		// `--record-serial`, whose path is operator-supplied and taken as given.
		std::string capture_directory{ DEFAULT_CAPTURE_DIRECTORY };

		// Capture-replay pacing (developer mode only; see --replay-filename).
		// replay_frame_period_ms is the wall-clock period between successive
		// read/parse cycles when replaying a capture, so frames are delivered at
		// roughly the bus's natural inter-frame rate instead of as fast as the
		// parser will accept them (0 = unpaced / as fast as possible).
		// replay_speed scales that period (>1 faster, <1 slower).
		std::uint32_t replay_frame_period_ms{ 15 };
		double replay_speed{ 1.0 };

		// On in a debug build and off in a release build, unless the user says so.
		bool tracy_enabled{ Profiling::TRACY_IS_ON_BY_DEFAULT };
		bool tracy_is_set_by_user{ false };
	};
	using DeveloperSettings = tagDeveloperSettings;

	class OptionsProcessor
	{
	public:
		OptionsProcessor();

	private:
		AppOptionPtr OPTION_DEVMODE{ make_appoption("dev-mode", "Enable developer mode", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_DEVREPLAYFILE{ make_appoption("replay-filename", "Developer replay file that supplies the test data", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_SIMULATEDPOOL{ make_appoption("simulated-pool", "DEV: use a simulated controller and pool in place of a serial port, to try the app without a pool. Use it with --dev-mode", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_DEVRECORDFILE{ make_appoption("record-serial", "Record the serial port data to a file, so that you can replay it later", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_CAPTUREDIRECTORY{ make_appoption("capture-directory", "Directory for the serial captures that you start from the diagnostics UI or API. You also download the captures from this directory. This does not change --record-serial", boost::program_options::value<std::string>()->default_value(std::string{ DEFAULT_CAPTURE_DIRECTORY })) };
		AppOptionPtr OPTION_DECODE_TO_MASTER{ make_appoption("decode-to-master", "DEV: decode and log the RS-485 frames that go TO the master (0x00). This only observes the bus, and does not emulate or replay", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_REPLAY_FRAME_PERIOD{ make_appoption("replay-frame-period", "DEV: time between frames in a capture replay, in milliseconds. This makes --replay-filename run at the usual rate of the bus (0 = as fast as possible)", boost::program_options::value<std::uint32_t>()->default_value(15)) };
		AppOptionPtr OPTION_REPLAY_SPEED{ make_appoption("replay-speed", "DEV: speed factor of a capture replay, applied to --replay-frame-period (>1 faster, <1 slower)", boost::program_options::value<double>()->default_value(1.0)) };
		AppOptionPtr OPTION_TRACY{ make_appoption("tracy", "Tracy profiler. Tracy shows where the time goes, to find the cause of a slow app. While it is on, other devices on your network can connect to it without a password and can read data of the app. Turn it on only on a network that you trust, and turn it off after use. Without this option, it is on in a debug build and off in a release build", boost::program_options::value<bool>()->implicit_value(true)) };
		AppOptionPtr OPTION_PROFILER{ make_appoption("profiler", "DEV: select the profiling backend to start at startup: tracy, uprof, or vtune (not case-sensitive). The value tracy is the same as --tracy true. If the build does not include the backend, the app reports that it is unavailable, and profiling stays disabled", boost::program_options::value<AqualinkAutomate::Types::ProfilerTypes>()->multitoken()) };

		// One `--loglevel-<channel>` option per Logging::Channel value, built in
		// the constructor by enumerating the Channel enum (no manual per-channel
		// repetition). Keyed by channel so Process()/Validate() can iterate.
		std::map<Logging::Channel, AppOptionPtr> OPTION_LOGLEVELS;

		// Aggregate of every option this processor contributes (the fixed options
		// plus the per-channel log-level options), assembled in the constructor.
		std::vector<AppOptionPtr> DeveloperOptionsCollection;

	public:
		using SettingsType = DeveloperSettings;

	public:
		std::string Name() const { return SettingsType::AreaName(); }
		boost::program_options::options_description Options() const;

		void Validate(const boost::program_options::variables_map& vm) const;
		std::expected<SettingsType, ErrorCodes::Options_ErrorCodes> Process(boost::program_options::variables_map& vm) const;
	};

}
// namespace AqualinkAutomate::Options::Developer
