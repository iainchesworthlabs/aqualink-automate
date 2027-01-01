#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string_view>

#include "devices/command_routes.h"
#include "devices/iaq_direct_device.h"
#include "devices/jandy_device_types.h"

namespace AqualinkAutomate::Devices
{

	namespace
	{
		using enum CommandKind;
		using enum RouteSpeed;
		using enum RouteDevice;
		using Jandy::Startup::PanelFeature;

		constexpr std::array COMMAND_ROUTES
		{
			// The Serial Adapter sets a state. The direct panel can only change it, so it comes second.
			CommandRoute{ SwitchAuxillary,  SerialAdapter, PanelFeature::SerialAdapter, OneMessage },
			CommandRoute{ SwitchAuxillary,  DirectPanel,   PanelFeature::DirectSwitching, OneMessage },
			CommandRoute{ SwitchAuxillary,  TouchPanel,    PanelFeature::AqualinkTouch, OneMessage },
			CommandRoute{ SwitchAuxillary,  OneTouch,      PanelFeature::OneTouch,      Menus },

			// The direct panel is there only if the panel can use it, and is then preferred.
			CommandRoute{ SetTemperature,   DirectPanel,   PanelFeature::DirectSetpoints, OneMessage },
			CommandRoute{ SetTemperature,   SerialAdapter, PanelFeature::SerialAdapter, OneMessage },
			CommandRoute{ SetTemperature,   TouchPanel,    PanelFeature::AqualinkTouch, Pages },
			CommandRoute{ SetTemperature,   OneTouch,      PanelFeature::OneTouch,      Menus },

			CommandRoute{ SetChlorinator,   TouchPanel,    PanelFeature::AqualinkTouch, Pages },
			CommandRoute{ SetChlorinator,   OneTouch,      PanelFeature::OneTouch,      Menus },

			CommandRoute{ BoostChlorinator, TouchPanel,    PanelFeature::AqualinkTouch, Pages },
			CommandRoute{ BoostChlorinator, OneTouch,      PanelFeature::OneTouch,      Menus },

			CommandRoute{ SetCirculation,   SerialAdapter, PanelFeature::SerialAdapter, OneMessage },
			CommandRoute{ SetCirculation,   DirectPanel,   PanelFeature::DirectSwitching, OneMessage },
			CommandRoute{ SwitchHeater,     SerialAdapter, PanelFeature::SerialAdapter, OneMessage },
			CommandRoute{ SwitchHeater,     DirectPanel,   PanelFeature::DirectSwitching, OneMessage },
			CommandRoute{ SetLight,         DirectPanel,   PanelFeature::DirectLights, OneMessage },
			CommandRoute{ SetLaminarPattern, OneTouch,     PanelFeature::OneTouch,      Menus },
			CommandRoute{ ChangeChemistryController, OneTouch, PanelFeature::OneTouch, Menus },

			// No one-message command is known for the freeze set point.
			CommandRoute{ ChangeFreezeSetPoint, TouchPanel, PanelFeature::AqualinkTouch, Pages },
			CommandRoute{ ChangeFreezeSetPoint, OneTouch,   PanelFeature::OneTouch,      Menus },
			CommandRoute{ ChangeSecondSetPoint, DirectPanel, PanelFeature::DirectSetpoints, OneMessage },
			CommandRoute{ ChangeSecondSetPoint, TouchPanel, PanelFeature::AqualinkTouch, Pages },
			CommandRoute{ ChangeSecondSetPoint, OneTouch,   PanelFeature::OneTouch,      Menus },

			CommandRoute{ PressPageButton,  TouchPanel,    PanelFeature::AqualinkTouch, OneMessage },

			CommandRoute{ WriteProgram,     TouchPanel,    PanelFeature::AqualinkTouch, Pages },
			CommandRoute{ WriteProgram,     OneTouch,      PanelFeature::OneTouch,      Menus },
			CommandRoute{ ReadProgram,      TouchPanel,    PanelFeature::AqualinkTouch, Pages },
			CommandRoute{ ReadProgram,      OneTouch,      PanelFeature::OneTouch,      Menus }
		};

		std::optional<RouteDevice> TypeOf(const Interfaces::IDevice& device)
		{
			if (nullptr != dynamic_cast<const IAQDirectDevice*>(&device))
			{
				return DirectPanel;
			}

			const auto* id = dynamic_cast<const JandyDeviceType*>(&device.DeviceId());
			if (nullptr == id)
			{
				return std::nullopt;
			}

			switch (id->Class())
			{
			case DeviceClasses::SerialAdapter:
				return SerialAdapter;
			case DeviceClasses::AqualinkTouch:
			case DeviceClasses::IAQ:
				return TouchPanel;
			case DeviceClasses::OneTouch:
				return OneTouch;
			default:
				return std::nullopt;
			}
		}

		auto Locate(CommandKind command, RouteDevice via)
		{
			return std::ranges::find_if(COMMAND_ROUTES, [command, via](const CommandRoute& candidate)
				{
					return (candidate.command == command) && (candidate.via == via);
				});
		}

		RouteSpeed SpeedFromPriority(Capabilities::ActuationPriority priority)
		{
			switch (priority)
			{
			case Capabilities::ActuationPriority::High:
				return OneMessage;
			case Capabilities::ActuationPriority::Medium:
				return Pages;
			case Capabilities::ActuationPriority::Low:
				return Menus;
			default:
				return LastResort;
			}
		}
	}
	// unnamed namespace

	std::optional<CommandRoute> FindRoute(CommandKind command, RouteDevice via)
	{
		const auto route = Locate(command, via);
		return (COMMAND_ROUTES.end() != route) ? std::optional{ *route } : std::nullopt;
	}

	std::optional<RouteRank> RankOf(CommandKind command, const Interfaces::IDevice& device, Capabilities::ActuationPriority priority, std::string_view panel_revision)
	{
		const auto via = TypeOf(device);
		const auto route = via.has_value() ? Locate(command, via.value()) : COMMAND_ROUTES.end();
		const auto position = static_cast<std::size_t>(std::distance(COMMAND_ROUTES.begin(), route));
		if (COMMAND_ROUTES.end() == route)
		{
			return RouteRank{ SpeedFromPriority(priority), position };
		}

		// The direct panel itself has only the features that are on. A person can turn them on for a
		// revision that is too old.
		return ((DirectPanel == route->via) || Jandy::Startup::IsFeatureUsable(route->needs, panel_revision)) ? std::optional{ RouteRank{ route->speed, position } } : std::nullopt;
	}

}
// namespace AqualinkAutomate::Devices
