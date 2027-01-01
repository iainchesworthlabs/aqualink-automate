#pragma once

#include <compare>
#include <cstddef>
#include <optional>
#include <string_view>

#include "devices/capabilities/actuation_types.h"
#include "interfaces/idevice.h"
#include "startup/jandy_panel_features.h"

namespace AqualinkAutomate::Devices
{

	// What a person or a schedule can ask of the panel.
	enum class CommandKind
	{
		SwitchAuxillary,
		SetTemperature,
		SetChlorinator,
		BoostChlorinator,
		SetCirculation,
		SwitchHeater,
		SetLight,
		SetLaminarPattern,
		ChangeChemistryController,
		ChangeFreezeSetPoint,
		ChangeSecondSetPoint,
		PressPageButton,
		WriteProgram,
		ReadProgram
	};

	// How much a route has to send before the command takes effect, fastest first.
	enum class RouteSpeed
	{
		OneMessage,      // one command in the reply to a poll
		Pages,           // some page changes, then the complete value
		Menus,           // a menu walk, and a key press for each step of a value
		LastResort
	};

	// The kind of device that sends a command.
	enum class RouteDevice
	{
		SerialAdapter,
		DirectPanel,     // the 0xA0-0xA3 half of an iAqualink
		TouchPanel,      // the 0x30-0x33 half, which shows pages
		OneTouch
	};

	// One way to send one command. To use a new message from a later panel revision, add a
	// PanelFeature with its minimum revision, then add its route to the table in the .cpp file.
	struct CommandRoute
	{
		CommandKind command;
		RouteDevice via;
		Jandy::Startup::PanelFeature needs;
		RouteSpeed speed;
	};

	std::optional<CommandRoute> FindRoute(CommandKind command, RouteDevice via);

	// The order in which to try routes: the lowest is best. Equal speeds keep the order of the table.
	struct RouteRank
	{
		RouteSpeed speed;
		std::size_t position;

		auto operator<=>(const RouteRank&) const = default;
	};

	// The rank of `device` for `command` on a panel of this revision. Returns nullopt if the panel
	// is too old for the route. A device with no route in the table gets a rank from its own
	// priority, and is thus never lost.
	std::optional<RouteRank> RankOf(CommandKind command, const Interfaces::IDevice& device, Capabilities::ActuationPriority priority, std::string_view panel_revision);

}
// namespace AqualinkAutomate::Devices
