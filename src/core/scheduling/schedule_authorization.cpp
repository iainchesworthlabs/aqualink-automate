#include <format>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/uuid/uuid_io.hpp>

#include "auth/entitlement_vocabulary.h"
#include "auth/policy_engine.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/data_hub.h"
#include "scheduling/schedule_authorization.h"

namespace AqualinkAutomate::Scheduling
{

	namespace
	{
		// The control-type entitlement a non-button action requires.
		constexpr std::string_view ActionEntitlement(ActionType type)
		{
			using enum ActionType;

			switch (type)
			{
			case PoolSetpoint:
			case SpaSetpoint:
				return Auth::Vocabulary::EQUIPMENT_CONTROL_SETPOINTS;

			case ChlorinatorPercent:
			case SpaChlorinatorPercent:
			case ChlorinatorBoostOn:
			case ChlorinatorBoostOff:
				return Auth::Vocabulary::EQUIPMENT_CONTROL_CHLORINATOR;

			case CirculationMode:
				return Auth::Vocabulary::EQUIPMENT_CONTROL_CIRCULATION;

			case HeaterOn:
			case HeaterOff:
				return Auth::Vocabulary::EQUIPMENT_CONTROL_HEATER;

			case ButtonOn:
			case ButtonOff:
			case ButtonToggle:
				return Auth::Vocabulary::EQUIPMENT_CONTROL_AUX;
			}

			// No default case above, so the compiler reports an action type that is not mapped.
			return Auth::Vocabulary::EQUIPMENT_CONTROL_AUX;
		}

		std::vector<std::shared_ptr<Kernel::AuxillaryDevice>> ButtonTargets(const Action& action, const Kernel::DataHub& data_hub)
		{
			if (!action.target_id.has_value())
			{
				return data_hub.Devices.FindByLabel(action.target);
			}
			if (auto device = data_hub.Devices.FindById(action.target_id.value()); nullptr != device)
			{
				return { std::move(device) };
			}
			return {};
		}

		bool AuthorizeAction(const Auth::Subject& subject, const Action& action, const Kernel::DataHub& data_hub, bool auth_enabled, std::string& error)
		{
			const Auth::Environment environment{ .AuthEnabled = auth_enabled };

			const auto entitlement = ActionEntitlement(action.type);

			if (IsButtonAction(action.type))
			{
				// Resolve the target to the device id, or the label of an older schedule to the device id(s) it names — the same
				// identifier the live button route gates on — and require the
				// subject to be entitled for EVERY match.  An unresolved label is a
				// schedule targeting an unknown device: fail closed.
				const auto devices = ButtonTargets(action, data_hub);

				if (devices.empty())
				{
					// Posture off still means "no gate"; only reject under auth-mode.
					if (!auth_enabled)
					{
						return true;
					}

					error = std::format("schedule targets an unknown device '{}'", action.target);
					return false;
				}

				for (const auto& device : devices)
				{
					const auto device_id = boost::uuids::to_string(device->Id());
					const Auth::ResourceRef resource{ .Kind = "aux", .Id = device_id };

					if (Auth::Decision::Permit != Auth::PolicyEngine::Decide(subject, entitlement, resource, environment))
					{
						error = std::format("not entitled to control '{}' — a schedule may only perform actions you can perform directly", action.target);
						return false;
					}
				}

				return true;
			}

			// Non-button actions carry no per-resource grain in v1.
			if (Auth::Decision::Permit != Auth::PolicyEngine::Decide(subject, entitlement, {}, environment))
			{
				error = std::format("not entitled to '{}' — a schedule may only perform actions you can perform directly", entitlement);
				return false;
			}

			return true;
		}
	}
	// anonymous namespace

	bool AuthorizeScheduleAction(const Auth::Subject& subject, const Schedule& schedule, const Kernel::DataHub& data_hub, bool auth_enabled, std::string& error)
	{
		// Every action of a scene must be permitted, not only the first.
		for (std::size_t index = 0; index < schedule.ActionCount(); ++index)
		{
			if (!AuthorizeAction(subject, schedule.ActionAt(index), data_hub, auth_enabled, error))
			{
				return false;
			}
		}
		return true;
	}

}
// namespace AqualinkAutomate::Scheduling
