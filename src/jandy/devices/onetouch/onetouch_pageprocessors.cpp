#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <source_location>

#include <boost/regex.hpp>

#include "logging/logging.h"
#include "auxillaries/jandy_auxillary_id.h"
#include "auxillaries/jandy_auxillary_presence_override.h"
#include "auxillaries/jandy_auxillary_reconciliation.h"
#include "auxillaries/jandy_auxillary_span.h"
#include "auxillaries/jandy_auxillary_traits_types.h"
#include "devices/onetouch/onetouch_scraper.h"
#include "devices/onetouch/onetouch_schedule_parser.h"
#include "devices/onetouch/onetouch_screen_reader.h"
#include "factories/jandy_auxillary_factory.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/light_description.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/body_of_water.h"
#include "kernel/body_of_water_ids.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "startup/jandy_panel_features.h"
#include "utility/jandy_pool_configuration_decoder.h"
#include "utility/panel_date_time.h"
#include "utility/panel_model.h"
#include "utility/spa_switch_assignment.h"
#include "utility/string_manipulation.h"
#include "utility/string_conversion/auxillary_state_string_converter.h"
#include "utility/string_conversion/temperature_string_converter.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{

	void OneTouchScraper::PageProcessor_System(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_System", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_System page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 = Paddock Pools
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 =  01/18/11 Tue
			Info:   OneTouch Menu Line 03 =    7:13 PM
			Info:   OneTouch Menu Line 04 =
			Info:   OneTouch Menu Line 05 = Filter Pump OFF
			Info:   OneTouch Menu Line 06 =     Air 22`C
			Info:   OneTouch Menu Line 07 =
			Info:   OneTouch Menu Line 08 =
			Info:   OneTouch Menu Line 09 = Equipment ON/OFF
			Info:   OneTouch Menu Line 10 = OneTouch  ON/OFF
			Info:   OneTouch Menu Line 11 =    Menu / Help
		*/

		m_DataHub->Mode(Kernel::EquipmentMode::Normal);

		constexpr std::size_t DATE_LINE{ 2 };
		constexpr std::size_t TIME_LINE{ 3 };
		if (const auto panel_time = Utility::ParsePanelDateTime(page[DATE_LINE].Text, page[TIME_LINE].Text); panel_time.has_value())
		{
			m_DataHub->NotePanelClock(panel_time.value());
		}

		// Parse the temperature readings on the home page and route each by its area label
		// ("Air"/"Pool"/"Spa") rather than a fixed line number. The layout is model-dependent:
		// a single-body / shared-equipment panel shows water temp on line 5 and air on line 6,
		// but a dual-equipment panel lists both Pool Pump and Spa Pump, which pushes the air
		// line down (air is on line 7 on an RS-2/10 Dual). Scanning by area handles every
		// layout. Water temps only appear here while the corresponding pump is running.
		for (std::size_t line = 0; line < page.Size(); ++line)
		{
			auto temp = Utility::TemperatureStringConverter(Utility::TrimWhitespace(page[line].Text));
			if (!temp().has_value())
			{
				continue;
			}

			auto area = temp.TemperatureArea();
			if (!area.has_value())
			{
				continue;
			}

			// Setpoint commands use the unit of the panel.
			if (const auto units = temp.Units(); units.has_value())
			{
				m_DataHub->SystemTemperatureUnits(units.value());
			}

			auto area_lower = area.value();
			std::ranges::transform(area_lower, area_lower.begin(), [](unsigned char c){ return std::tolower(c); });

			if (area_lower.contains("air"))
			{
				m_DataHub->AirTemp(temp().value());
			}
			else if (area_lower.contains("pool"))
			{
				m_DataHub->PoolTemp(temp().value());
			}
			else if (area_lower.contains("spa"))
			{
				m_DataHub->SpaTemp(temp().value());
			}
		}
	}

	void OneTouchScraper::PageProcessor_Service([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_Service", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_Service page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 =
			Info:   OneTouch Menu Line 03 =  Service Mode
			Info:   OneTouch Menu Line 04 =
			Info:   OneTouch Menu Line 05 = No  operations
			Info:   OneTouch Menu Line 06 =  allowed here
			Info:   OneTouch Menu Line 07 =
			Info:   OneTouch Menu Line 08 =
			Info:   OneTouch Menu Line 09 =
			Info:   OneTouch Menu Line 10 =
			Info:   OneTouch Menu Line 11 =
		*/

		m_DataHub->Mode(Kernel::EquipmentMode::Service);
	}

	void OneTouchScraper::PageProcessor_PumpRemainsOn(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_PumpRemainsOn", std::source_location::current());

		/*
			The answer to a press on "Filter Pump", for about 5 seconds and only on the OneTouch with the press
			(training emulator, RS-8 Combo T.0.1). If spa mode is on, lines 05 and 06 are "while Spa" and "is ON",
			and the pump does not stop. A press on "Spa" has a page of its own: "Spa will remain ON ...".

			Info:   OneTouch Menu Line 03 =    Pump will
			Info:   OneTouch Menu Line 04 =    remain ON
			Info:   OneTouch Menu Line 05 =     during
			Info:   OneTouch Menu Line 06 =     Heater
			Info:   OneTouch Menu Line 07 =    Cool Down
		*/

		if (OneTouch::RowHasLabel(page, 5, "during"))
		{
			LogInfo(Channel::Devices, [this]() { return std::format("OneTouch ({}): Somebody switched the filter pump off. It stays on until the heater is cool", DeviceId()); });
			m_DataHub->NoteFilterPumpCommandedOff();
		}
	}

	void OneTouchScraper::PageProcessor_TimeOut(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_TimeOut", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_TimeOut page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 =
			Info:   OneTouch Menu Line 03 =  Timeout Mode
			Info:   OneTouch Menu Line 04 =
			Info:   OneTouch Menu Line 05 = No  operations
			Info:   OneTouch Menu Line 06 =  allowed here
			Info:   OneTouch Menu Line 07 =
			Info:   OneTouch Menu Line 08 =
			Info:   OneTouch Menu Line 09 =
			Info:   OneTouch Menu Line 10 =    02:57:39
			Info:   OneTouch Menu Line 11 =
		*/

		m_DataHub->Mode(Kernel::EquipmentMode::TimeOut);
		m_DataHub->TimeoutRemaining = Utility::TimeoutDurationStringConverter(Utility::TrimWhitespace(page[10].Text));
	}

	void OneTouchScraper::PageProcessor_OneTouch([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_OneTouch", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_OneTouch page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =
			Info:   OneTouch Menu Line 01 = All Off
			Info:   OneTouch Menu Line 02 =
			Info:   OneTouch Menu Line 03 = 
			Info:   OneTouch Menu Line 04 = Spa Mode     OFF
			Info:   OneTouch Menu Line 05 = 
			Info:   OneTouch Menu Line 06 = 
			Info:   OneTouch Menu Line 07 = Clean Mode   OFF
			Info:   OneTouch Menu Line 08 =
			Info:   OneTouch Menu Line 09 =
			Info:   OneTouch Menu Line 10 =  More OneTouch
			Info:   OneTouch Menu Line 11 =      System
		*/
	}

	void OneTouchScraper::PageProcessor_EquipmentOnOff(const Utility::ScreenDataPage& page)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_EquipmentOnOff", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_EquipmentOnOff page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 = Filter Pump  ***
			Info:   OneTouch Menu Line 01 = Spa           ON
			Info:   OneTouch Menu Line 02 = Pool Heat    ENA
			Info:   OneTouch Menu Line 03 = Spa Heat     OFF
			Info:   OneTouch Menu Line 04 = Solar Heat   OFF
			Info:   OneTouch Menu Line 05 = Aux1         OFF
			Info:   OneTouch Menu Line 06 = Aux2         OFF
			Info:   OneTouch Menu Line 07 = Aux3         OFF
			Info:   OneTouch Menu Line 08 = Aux4         OFF
			Info:   OneTouch Menu Line 09 = Aux5         OFF
			Info:   OneTouch Menu Line 10 = Aux6         OFF
			Info:   OneTouch Menu Line 11 =    ^^ More vv
		*/

		for (std::size_t row_index = 0; row_index < (page.Size() - 1); row_index++)
		{
			auto new_aux_state = Utility::AuxillaryStateStringConverter(Utility::TrimWhitespace(page[row_index].Text));

			if (auto aux_ptr = Factory::JandyAuxillaryFactory::Instance().OneTouchDevice_CreateDevice(new_aux_state); !aux_ptr.has_value())
			{
				LogTrace(Channel::Devices, [this, &page, row_index]() { return std::format("OneTouch ({}): Failed to create a device for this specific devic's row text: {}", DeviceId(), Utility::TrimWhitespace(page[row_index].Text)); });
			}
			else
			{
				auto new_device = aux_ptr.value();

				// An operator-forced Absent override must survive the next wire event too,
				// otherwise it flip-flops back the moment this page next reports the aux. Remove
				// any existing device for it (it may have been created by a different path, e.g.
				// the RSSA sweep) and skip creating a replacement.
				if (auto aux_id_opt = new_device->AuxillaryTraits.TryGet(Auxillaries::JandyAuxillaryId{});
					aux_id_opt.has_value() && (nullptr != m_PreferencesHub) && Auxillaries::IsForcedAbsent(aux_id_opt.value(), m_PreferencesHub->AuxPresenceOverrides))
				{
					if (auto existing = m_DataHub->Devices.FindById(new_device->Id()); nullptr != existing)
					{
						m_DataHub->Devices.Remove(existing);
					}
					continue;
				}

				// Aux devices carry a DETERMINISTIC stable id derived from the aux id, so a
				// device that already carries that id - a steady-state cache placeholder or one
				// discovered earlier this run - is found by id (independent of any custom label)
				// and updated in place. A LEGACY pre-stable-id cache placeholder (random id) is
				// reconciled away here, at this first live touch of the aux, so it never reaches
				// the MQTT/HA publishers as a duplicate (any cached custom label is preserved).
				if (ReconcileExistingEquipmentAux(new_device))
				{
					continue;
				}

				if (UpdateAuxNamedLikePump(new_device))
				{
					continue;
				}

				if (UpdateExistingPumpOrHeater(new_device))
				{
					continue;
				}

				m_DataHub->Devices.Add(new_device);
				m_DataHub->AdoptUntypedFilterPumps();

				// Collapse any legacy random-id placeholder for this aux onto the device just added.
				if (auto aux_id_opt = new_device->AuxillaryTraits.TryGet(Auxillaries::JandyAuxillaryId{}); aux_id_opt.has_value())
				{
					Auxillaries::RemoveOrphanAuxPlaceholders(m_DataHub->Devices, aux_id_opt.value(), new_device);
				}
			}
		}

		// After all the rows, because a level can only go to an auxillary that is in the device graph.
		for (std::size_t row_index = 0; row_index < (page.Size() - 1); row_index++)
		{
			UpdateDimmerLevel(Utility::AuxillaryStateStringConverter(Utility::TrimWhitespace(page[row_index].Text)));
		}

		m_DataHub->UpdateActiveBodiesFromPumps();
	}

	void OneTouchScraper::UpdateDimmerLevel(const Utility::AuxillaryStateStringConverter& row) const
	{
		using namespace Kernel::AuxillaryTraitsTypes;

		const auto label = row.Label();
		if (!label.has_value())
		{
			return;
		}

		const auto aux_id = Auxillaries::ParseAuxId(label.value());
		const auto aux = aux_id.has_value()
			? m_DataHub->Devices.FindById(Auxillaries::AuxStableId(aux_id.value()))
			: Auxillaries::FindAuxByCustomLabel(m_DataHub->Devices, label.value());
		if (nullptr == aux)
		{
			return;
		}

		const auto light = aux->AuxillaryTraits.TryGet(LightDescriptionTrait{});
		const bool is_dimmer = light.has_value() && (Kernel::LightTypes::Dimmer == light->Type);

		if (row.Level().has_value())
		{
			m_DataHub->UpdateLight(aux, Kernel::LightDescription::Dimmer(row.Level()));
		}
		else if (is_dimmer && (Kernel::AuxillaryStatuses::Off == row.State()))
		{
			m_DataHub->UpdateLight(aux, Kernel::LightDescription::Dimmer(uint8_t{ 0 }));
		}
	}

	bool OneTouchScraper::ReconcileExistingEquipmentAux(const std::shared_ptr<Kernel::AuxillaryDevice>& new_device) const
	{
		// Only aux devices carrying the deterministic stable id can be reconciled by id; a
		// device without it is always treated as new (added by the caller).
		if (!new_device->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}))
		{
			return false;
		}

		const auto aux_id = *(new_device->AuxillaryTraits[Auxillaries::JandyAuxillaryId{}]);
		auto existing = m_DataHub->Devices.FindById(new_device->Id());
		if (nullptr == existing)
		{
			return false;
		}

		// Grant the aux identity to a cache-restored placeholder (which lacks it).
		Auxillaries::EnsureAuxIdentity(existing, aux_id);
		if (auto status_opt = new_device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::AuxillaryStatusTrait{}); status_opt.has_value())
		{
			existing->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::AuxillaryStatusTrait{}, status_opt.value());
		}
		// This is real wire evidence -- clear any "synthesized by a forced-present operator
		// override, not yet independently confirmed" marker so the slot now reads as detected.
		existing->AuxillaryTraits.Set(Auxillaries::SynthesizedTrait{}, false);
		Auxillaries::RemoveOrphanAuxPlaceholders(m_DataHub->Devices, aux_id, existing);
		return true;
	}

	bool OneTouchScraper::UpdateAuxNamedLikePump(const std::shared_ptr<Kernel::AuxillaryDevice>& new_device) const
	{
		using namespace Kernel::AuxillaryTraitsTypes;

		const auto label = new_device->AuxillaryTraits.TryGet(LabelTrait{});
		if (!label.has_value() || (AuxillaryTypes::Pump != new_device->AuxillaryTraits.TryGet(AuxillaryTypeTrait{})))
		{
			return false;
		}

		const auto aux = Auxillaries::FindAuxByCustomLabel(m_DataHub->Devices, label.value());
		if (nullptr == aux)
		{
			return false;
		}

		Auxillaries::RemovePumpsNamedLikeAux(m_DataHub->Devices, aux);

		// A row in transition ("***") decodes as Unknown: keep the last real state.
		const auto status = new_device->AuxillaryTraits.TryGet(PumpStatusTrait{});
		if ((Kernel::PumpStatuses::Running == status) || (Kernel::PumpStatuses::Off == status))
		{
			aux->AuxillaryTraits.Set(AuxillaryStatusTrait{}, (Kernel::PumpStatuses::Running == status) ? Kernel::AuxillaryStatuses::On : Kernel::AuxillaryStatuses::Off);
			m_DataHub->EmitButtonStateChange(aux->Id(), ConvertStatusToString(aux), label.value());
		}
		return true;
	}

	bool OneTouchScraper::UpdateExistingPumpOrHeater(const std::shared_ptr<Kernel::AuxillaryDevice>& new_device)
	{
		using namespace Kernel::AuxillaryTraitsTypes;

		// This page states "off" outright. Equipment Status lists only what is on, so there it takes
		// a few rounds of its pages to tell (TurnOffUnlistedEquipment).
		const auto type = new_device->AuxillaryTraits.TryGet(AuxillaryTypeTrait{});
		const auto label = new_device->AuxillaryTraits.TryGet(LabelTrait{});
		if (!type.has_value() || !label.has_value() || (AuxillaryTypes::Pump != type.value() && AuxillaryTypes::Heater != type.value()))
		{
			return false;
		}

		// This row is newer than the pages counted so far.
		if (const auto listing = m_ListedEquipment.find(label.value()); m_ListedEquipment.end() != listing)
		{
			listing->second.PagesWithoutIt.clear();
		}

		bool found = false;
		for (const auto& existing : m_DataHub->DevicesOfType(type.value()))
		{
			if (existing->AuxillaryTraits.TryGet(LabelTrait{}) != label)
			{
				continue;
			}
			found = true;

			if (AuxillaryTypes::Pump == type.value())
			{
				// A row in transition ("***") decodes as Unknown: keep the last real state.
				const auto status = new_device->AuxillaryTraits.TryGet(PumpStatusTrait{});
				if (!status.has_value() || Kernel::PumpStatuses::Unknown == status.value())
				{
					// A pump that is on and in transition goes off after a delay.
					if (Kernel::AuxillaryTraitsTypes::LabelTrait::COMMON_LABEL_FILTER_PUMP == label.value())
					{
						m_DataHub->BeginHeaterCooldown(Kernel::DataHub::CooldownReason::FilterPumpOff);
					}
					continue;
				}
				existing->AuxillaryTraits.Set(PumpStatusTrait{}, status.value());
			}
			else
			{
				// Only "off" is taken from here. An enabled heater reads the same on this page
				// whether or not it is firing; Equipment Status tells the two apart.
				if (new_device->AuxillaryTraits.TryGet(HeaterStatusTrait{}) != Kernel::HeaterStatuses::Off)
				{
					continue;
				}
				existing->AuxillaryTraits.Set(HeaterStatusTrait{}, Kernel::HeaterStatuses::Off);
			}

			m_DataHub->EmitButtonStateChange(existing->Id(), ConvertStatusToString(existing), label.value());
		}
		return found;
	}

	void OneTouchScraper::PageProcessor_EquipmentStatus(const Utility::ScreenDataPage& page)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_EquipmentStatus", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_EquipmentStatus page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 = Equipment Status    Equipment Status	Equipment Status
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 = Intelliflo VS 3		Intelliflo VS 3		Intelliflo VF 2
			Info:   OneTouch Menu Line 03 =  *** Priming ***		   RPM: 2750		  RPM: 2250
			Info:   OneTouch Menu Line 04 =     Watts: 100           Watts: 600		    Watts: 55
			Info:   OneTouch Menu Line 05 =                            GPM: 55		      GPM: 80
			Info:   OneTouch Menu Line 06 =
			Info:   OneTouch Menu Line 07 =
			Info:   OneTouch Menu Line 08 =
			Info:   OneTouch Menu Line 09 =
			Info:   OneTouch Menu Line 10 =
			Info:   OneTouch Menu Line 11 =
		*/

		// Do not set the mode here. In service mode, the controller continues to show this page: about
		// 5 seconds of each 35. Only the home page shows that service mode or timeout mode ended.

		// Member-function-pointer table (built once, static const) replaces the previous
		// per-call vector of nine std::bind closures (each a heap allocation per status
		// page).  Pointer-to-member is a trivial value type, so this incurs no per-message
		// allocation.
		using ScreenLineProcessor = void (OneTouchScraper::*)(const Utility::ScreenDataPage&, const uint8_t);

		static constexpr std::array<ScreenLineProcessor, 10> line_processors
		{
			&OneTouchScraper::StatusProcessor_FilterPump,
			&OneTouchScraper::StatusProcessor_BodyPump,
			&OneTouchScraper::StatusProcessor_SolarHeat,
			&OneTouchScraper::StatusProcessor_HeatPump,
			&OneTouchScraper::StatusProcessor_Chiller,
			&OneTouchScraper::StatusProcessor_PoolHeat,
			&OneTouchScraper::StatusProcessor_SpaHeat,
			&OneTouchScraper::StatusProcessor_AquaPurePercentage,
			&OneTouchScraper::StatusProcessor_SaltLevelPPM,
			&OneTouchScraper::StatusProcessor_CheckAquaPure
		};

		for (const auto matcher_processor : line_processors)
		{
			// Ignore line 0 on every page as it's the "Equipment Status" title line...

			for (std::size_t line_index = 1; line_index < page.Size(); ++line_index)
			{
				if (page[line_index].Text.empty())
				{
					// Ignore empty lines...
				}
				else
				{
					(this->*matcher_processor)(page, static_cast<uint8_t>(line_index));
				}
			}
		}

		TurnOffUnlistedEquipment(page);
		m_DataHub->UpdateActiveBodiesFromPumps();
	}

	void OneTouchScraper::PageProcessor_SelectSpeed([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_SelectSpeed", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_SelectSpeed page.", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_MenuHelp([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_MenuHelp", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_MenuHelp page.", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_SetTemperature(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_SetTemperature", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_SetTemperature page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =     Set Temp
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 = Pool Heat   90`F
			Info:   OneTouch Menu Line 03 = Spa Heat   102`F
			Info:   OneTouch Menu Line 04 =
			Info:   OneTouch Menu Line 05 = Maintain     OFF
			Info:   OneTouch Menu Line 06 = Hours  12AM-12AM
			Info:   OneTouch Menu Line 07 =
			Info:   OneTouch Menu Line 08 = Highlight an
			Info:   OneTouch Menu Line 09 = item and press
			Info:   OneTouch Menu Line 10 = Select
			Info:   OneTouch Menu Line 11 =
		*/

		// Parse the heat setpoints by their area label ("Pool Heat" / "Spa Heat") rather than a
		// fixed line. The values live on lines 2/3 on the models seen so far, but scanning by
		// area is robust to layout shifts and matches the home-page approach. The labels are two
		// words and spa setpoints can be 100`F+, both of which the temperature converter now
		// handles (this is what made Combo setpoints decode as null previously -- see OBS-03).
		for (std::size_t line = 0; line < page.Size(); ++line)
		{
			auto temp = Utility::TemperatureStringConverter(Utility::TrimWhitespace(page[line].Text));
			if (!temp().has_value())
			{
				continue;
			}

			auto area = temp.TemperatureArea();
			if (!area.has_value())
			{
				continue;
			}

			// Setpoint commands use the unit of the panel.
			if (const auto units = temp.Units(); units.has_value())
			{
				m_DataHub->SystemTemperatureUnits(units.value());
			}

			auto area_lower = area.value();
			std::ranges::transform(area_lower, area_lower.begin(), [](unsigned char c){ return std::tolower(c); });

			// "Spa Heat" before "Pool Heat": neither label contains the other's keyword, but
			// guard order keeps it unambiguous if a future label ever does.
			if (area_lower.contains("spa"))
			{
				m_DataHub->SpaTempSetpoint(temp().value());
			}
			else if (area_lower.contains("pool") || ("temp1" == area_lower))
			{
				m_DataHub->PoolTempSetpoint(temp().value());
			}
			else if ("temp2" == area_lower)
			{
				m_DataHub->PoolTempSetpoint2(temp().value());
			}
		}
	}

	void OneTouchScraper::PageProcessor_SpaSwitch(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_SpaSwitch", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_SpaSwitch page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =    Spa Switch
			Info:   OneTouch Menu Line 03 = 1:1     Spa Jets
			Info:   OneTouch Menu Line 04 = 1:2   Pool Light
			Info:   OneTouch Menu Line 05 = 1:3   Air Blower
			Info:   OneTouch Menu Line 06 = 1:4     Spillway
			Info:   OneTouch Menu Line 07 = 2:1     Swim Jet
			...
		*/

		// Scan every line for a "<switch>:<button>  <function>" assignment row and store it into the
		// controller-agnostic DataHub map -- the SAME parser the iAQ path uses. Non-assignment lines
		// (the title, blanks, footer help text) are rejected by the parser. Gating to this page (the
		// detector matched "Spa Switch" at line 0) keeps the home-screen clock ("1:20 PM") out.
		for (std::size_t line = 0; line < page.Size(); ++line)
		{
			if (const auto assignment = Utility::ParseSpaSwitchAssignmentLine(page[line].Text))
			{
				m_DataHub->SetSpaSwitchAssignment(assignment->switch_number, assignment->button_number, assignment->function);
				LogDebug(Channel::Devices, [this, &assignment]() { return std::format("OneTouch ({}): spa-switch assignment {}:{} -> '{}'", DeviceId(), assignment->switch_number, assignment->button_number, assignment->function); });
			}
		}
	}

	void OneTouchScraper::PageProcessor_SpaLink(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_SpaLink", std::source_location::current());

		/*
			Info:   OneTouch Menu Line 00 =     Spa-Link
			Info:   OneTouch Menu Line 01 =   Button Setup
			Info:   OneTouch Menu Line 03 = 1            Spa
			Info:   OneTouch Menu Line 04 = 2       Spa Heat
			...
			Info:   OneTouch Menu Line 09 = 7     Pool Light
		*/
		if (!page[1].Text.contains("Button Setup"))
		{
			return;
		}

		for (std::size_t line = 2; line < page.Size(); ++line)
		{
			if (const auto assignment = Utility::ParseSpaLinkAssignmentLine(page[line].Text); assignment.has_value())
			{
				m_DataHub->SpaLink.SeeRow(assignment->button_number, assignment->function);
			}
		}
	}

	void OneTouchScraper::PageProcessor_SetTime([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_SetTime", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_SetTime page.", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_SystemSetup([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_SystemSetup", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_SystemSetup page.", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_FreezeProtect(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_FreezeProtect", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_FreezeProtect page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =  Freeze Protect
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 =
			Info:   OneTouch Menu Line 03 = Temp        38`F
			Info:   OneTouch Menu Line 04 =
			Info:   OneTouch Menu Line 05 =
			Info:   OneTouch Menu Line 06 = Use Arrow Keys
			Info:   OneTouch Menu Line 07 = to set value.
			Info:   OneTouch Menu Line 08 = Press SELECT
			Info:   OneTouch Menu Line 09 = to continue.
			Info:   OneTouch Menu Line 10 =
			Info:   OneTouch Menu Line 11 =
		*/

		if (auto temperature = Utility::TemperatureStringConverter(Utility::TrimWhitespace(page[3].Text)); temperature().has_value())
		{
			m_DataHub->FreezeProtectPoint(temperature().value());
		}
	}

	void OneTouchScraper::PageProcessor_Boost([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_Boost", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_Boost page.", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_SetAquapure(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_SetAquapure", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_SetAquapure page.", DeviceId()); });

		/*
			Set AquaPure page (verified vs onetouch_chlorinator.cap):
			Info:   OneTouch Menu Line 00 = Set AQUAPURE
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 =
			Info:   OneTouch Menu Line 03 = Set Pool to:  45%
			Info:   OneTouch Menu Line 04 = Set Spa to:   50%
			...
			Pool % = line 3, Spa % = line 4 - the same rows the value editor drives
			(see SETAQUAPURE_POOL_LINE / SETAQUAPURE_SPA_LINE and ValueEdit_ProcessStep).
		*/

		// Read the first contiguous digit run of a row as a 0-100 percentage, mirroring
		// DisplayedValue(); returns nullopt when the row carries no parseable value yet
		// (page not fully rendered / value blanked mid-edit), so we simply wait.
		const auto parse_percent = [](const std::string& text) -> std::optional<uint8_t>
		{
			int value{ 0 };
			bool found{ false };
			for (const char c : text)
			{
				if (c >= '0' && c <= '9') { value = (value * 10) + (c - '0'); found = true; }
				else if (found) { break; }
			}
			if (!found || value > 100) { return std::nullopt; }
			return static_cast<uint8_t>(value);
		};

		const auto pool_pct = (page.Size() > SETAQUAPURE_POOL_LINE) ? parse_percent(page[SETAQUAPURE_POOL_LINE].Text) : std::nullopt;
		const auto spa_pct = (page.Size() > SETAQUAPURE_SPA_LINE) ? parse_percent(page[SETAQUAPURE_SPA_LINE].Text) : std::nullopt;

		if (!pool_pct.has_value() && !spa_pct.has_value())
		{
			// Nothing parseable on this render - wait for the next page update.
			return;
		}

		if (!m_DataHub)
		{
			return;
		}

		using namespace Kernel::AuxillaryTraitsTypes;

		// The Set AquaPure page only exists on a panel with a salt chlorinator, so reaching
		// it proves an SWG is present.  Create the chlorinator auxillary if the AquaRite wire
		// path has not already (AQUARITE_Percent only creates it once the cell first generates),
		// mirroring AquariteDevice::EnsureChlorinatorDeviceExists so the configured setpoint can
		// be shown even while the cell is idle.
		auto chlorinators = m_DataHub->Chlorinators();
		if (chlorinators.empty())
		{
			LogInfo(Channel::Devices, [this]() { return std::format("OneTouch ({}): Creating chlorinator device from Set AquaPure menu scrape", DeviceId()); });

			auto ptr = std::make_shared<Kernel::AuxillaryDevice>(AuxillaryTypes::Chlorinator, std::string{ "AquaPure" });
			ptr->AuxillaryTraits.Set(ChlorinatorStatusTrait{}, Kernel::ChlorinatorStatuses::Off);
			ptr->AuxillaryTraits.Set(BodyOfWaterTrait{}, Kernel::BodyOfWaterIds::Shared);
			m_DataHub->Devices.Add(std::move(ptr));

			chlorinators = m_DataHub->Chlorinators();
		}

		if (chlorinators.empty())
		{
			return;
		}

		if (pool_pct.has_value())
		{
			m_DataHub->ShowReportedChlorinatorSetpoint(Kernel::BodyOfWaterIds::Pool, pool_pct.value());
			LogDebug(Channel::Devices, [this, &pool_pct]() { return std::format("OneTouch ({}): scraped configured Pool chlorinator setpoint -> {}%", DeviceId(), pool_pct.value()); });
		}
		if (spa_pct.has_value())
		{
			m_DataHub->ShowReportedChlorinatorSetpoint(Kernel::BodyOfWaterIds::Spa, spa_pct.value());
			LogDebug(Channel::Devices, [this, &spa_pct]() { return std::format("OneTouch ({}): scraped configured Spa chlorinator setpoint -> {}%", DeviceId(), spa_pct.value()); });
		}
	}

	void OneTouchScraper::PageProcessor_Version(const Utility::ScreenDataPage& page)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_Version", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_Version page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 =
			Info:   OneTouch Menu Line 03 =
			Info:   OneTouch Menu Line 04 =     B0029221
			Info:   OneTouch Menu Line 05 =    RS-8 Combo
			Info:   OneTouch Menu Line 06 =
			Info:   OneTouch Menu Line 07 =    REV T.0.1
			Info:   OneTouch Menu Line 08 =
			Info:   OneTouch Menu Line 09 =
			Info:   OneTouch Menu Line 10 =
			Info:   OneTouch Menu Line 11 =
		*/

		// The REV page carries the same model/type/revision + pool configuration as the cold-start
		// splash, so it shares PageProcessor_StartUp's decode. Previously this processor built the
		// bodies of water with its own inline switch that never marked the active body; routing the
		// build through DecodePanelConfiguration -> ApplyPoolConfiguration (as StartUp does) keeps
		// the two call sites consistent.
		DecodePanelConfiguration(page);
	}

	void OneTouchScraper::DecodePanelConfiguration(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::DecodePanelConfiguration", std::source_location::current());

		SetPanelConfiguration(Utility::TrimWhitespace(page[4].Text), Utility::TrimWhitespace(page[5].Text), Utility::TrimWhitespace(page[7].Text));
	}

	void OneTouchScraper::SetPanelConfiguration(const std::string& model_number, const std::string& panel_type, const std::string& fw_revision) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::SetPanelConfiguration", std::source_location::current());

		// The rows of a menu that scrolls can also match the detectors of these pages. Ignore such a
		// page, so that it does not replace the details that the panel gave before.
		if (!Utility::IsPanelType(panel_type) || !Jandy::Startup::ParsePanelRevision(fw_revision).has_value())
		{
			LogDebug(Channel::Devices, [this, &panel_type, &fw_revision]() { return std::format("OneTouch ({}): Not a version page: type '{}', revision '{}'", DeviceId(), panel_type, fw_revision); });
			return;
		}

		Utility::PoolConfigurationDecoder pool_config_decoder(panel_type);

		// Handle autodetect vs user-specified configuration.
		if (m_DataHub->PoolConfigurationSource == Kernel::ConfigurationSource::UserSpecified
			&& pool_config_decoder.Configuration() != m_DataHub->PoolConfiguration)
		{
			LogWarning(Channel::Equipment, [this, &pool_config_decoder]() { return std::format("Autodetected pool configuration '{}' disagrees with user-specified '{}'",
				magic_enum::enum_name(pool_config_decoder.Configuration()),
				magic_enum::enum_name(m_DataHub->PoolConfiguration)); });
			// User specification takes precedence; do not override.
		}
		else
		{
			// This also adds the bodies of water, unless a user-specified configuration or the equipment
			// cache added them before. An auto-detected single body is a pool: only the user can say
			// that it is a spa.
			m_DataHub->ApplyPoolConfiguration(pool_config_decoder.Configuration(), m_DataHub->PoolConfigurationSource);
		}

		m_DataHub->SystemBoard = pool_config_decoder.SystemBoard();
		m_DataHub->ExpectedAuxillaryCount = pool_config_decoder.AuxillaryCount();
		m_DataHub->ExpectedPowerCenterCount = pool_config_decoder.PowerCenterCount();
		if (!model_number.empty())
		{
			// The start page comes in rows, and can be read before the row with the model.
			m_DataHub->EquipmentVersions.Set("Model", model_number);
		}
		m_DataHub->EquipmentVersions.Set("Type", panel_type);
		m_DataHub->EquipmentVersions.Set("Revision", fw_revision);

		// The model is now known, so the set of auxillary relays it can physically have is too.
		// Drop any auxillary outside that span: a device invented by an earlier blind status
		// sweep, or one restored from an equipment cache written before that sweep was bounded.
		// Doing it here (rather than only at discovery) is what stops a persisted phantom from
		// outliving the fix.
		if (const auto removed = Auxillaries::PruneAuxillariesOutsideSpan(m_DataHub->Devices, Auxillaries::AuxillaryModelSpan::FromDataHub(*m_DataHub)); 0 != removed)
		{
			LogInfo(Channel::Devices, [this, removed, &panel_type]() { return std::format("OneTouch ({}): Removed {} auxillary device(s) that a {} cannot have", DeviceId(), removed, panel_type); });
		}

		LogInfo(Channel::Devices, [&model_number, &panel_type, &fw_revision]() { return std::format("Aqualink Power Center - Model: {}, Type: {}, Rev: {}", model_number, panel_type, fw_revision); });
	}

	void OneTouchScraper::PageProcessor_DiagnosticsSensors(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_DiagnosticsSensors", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_DiagnosticsSensors page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 = Model   B0029221
			Info:   OneTouch Menu Line 01 = Type  RS-8 Combo
			Info:   OneTouch Menu Line 02 = Firmware   T.0.1
			Info:   OneTouch Menu Line 03 =
			Info:   OneTouch Menu Line 04 =     
			Info:   OneTouch Menu Line 05 = 
			Info:   OneTouch Menu Line 06 =     Sensors
			Info:   OneTouch Menu Line 07 = Water         OK
			Info:   OneTouch Menu Line 08 = Air           OK
			Info:   OneTouch Menu Line 09 = Solar		  OK
			Info:   OneTouch Menu Line 10 =
			Info:   OneTouch Menu Line 11 =       Next 
		*/

		// The equipment cache gives the system board, but not the revision.
		if ((Kernel::SystemBoards::Unknown != m_DataHub->SystemBoard)
			&& Jandy::Startup::ParsePanelRevision(m_DataHub->EquipmentVersions.FirmwareRevision()).has_value())
		{
			return;
		}

		// The panel sends its first screen only when it starts contact with the device. If the app
		// restarts quickly, the panel does not see that, and this page is the only one with the model.
		const auto value_of = [&page](std::size_t line, std::string_view label) -> std::string
			{
				const auto text = Utility::TrimWhitespace(page[line].Text);
				return text.starts_with(label) ? Utility::TrimWhitespace(text.substr(label.size())) : std::string{};
			};
		const auto firmware = value_of(2, "Firmware");
		SetPanelConfiguration(value_of(0, "Model"), value_of(1, "Type"), firmware.empty() ? firmware : std::format("REV {}", firmware));
	}

	void OneTouchScraper::PageProcessor_DiagnosticsRemotes([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_DiagnosticsRemotes", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_DiagnosticsRemotes page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =     Remotes
			Info:   OneTouch Menu Line 01 = 
			Info:   OneTouch Menu Line 02 = OneTouch       4
			Info:   OneTouch Menu Line 03 = LX Htr         1
			Info:   OneTouch Menu Line 04 =                1
			Info:   OneTouch Menu Line 05 = (Not Compatible)
			Info:   OneTouch Menu Line 06 = Spa Sw Board   1
			Info:   OneTouch Menu Line 07 = 
			Info:   OneTouch Menu Line 08 = 
			Info:   OneTouch Menu Line 09 = 
			Info:   OneTouch Menu Line 10 =
			Info:   OneTouch Menu Line 11 =       Next
		*/
	}

	void OneTouchScraper::PageProcessor_DiagnosticsErrors([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_DiagnosticsErrors", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_DiagnosticsErrors page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =      Errors              Errors
			Info:   OneTouch Menu Line 01 = 
			Info:   OneTouch Menu Line 02 = 
			Info:   OneTouch Menu Line 03 =                     Heater   Gas Sw
			Info:   OneTouch Menu Line 04 =
			Info:   OneTouch Menu Line 05 =    No Errors   
			Info:   OneTouch Menu Line 06 =     
			Info:   OneTouch Menu Line 07 = 
			Info:   OneTouch Menu Line 08 = 
			Info:   OneTouch Menu Line 09 = 
			Info:   OneTouch Menu Line 10 =
			Info:   OneTouch Menu Line 11 =    Continue            Continue
		*/
	}

	void OneTouchScraper::PageProcessor_LabelAuxList([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_LabelAuxList", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_LabelAuxList page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =    Label Aux
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 = Aux1           >
			Info:   OneTouch Menu Line 03 = Aux2           >
			Info:   OneTouch Menu Line 04 = Aux3           >
			Info:   OneTouch Menu Line 05 = Aux4           >
			Info:   OneTouch Menu Line 06 = Aux5           >
			Info:   OneTouch Menu Line 07 = Aux6           >
			Info:   OneTouch Menu Line 08 = Aux7           >
			Info:   OneTouch Menu Line 09 = Aux B1         >
			Info:   OneTouch Menu Line 10 =    ^^ More vv
			Info:   OneTouch Menu Line 11 =           
		*/
	}

	void OneTouchScraper::PageProcessor_LabelAux(const Utility::ScreenDataPage& page) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_LabelAux", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_LabelAux page.", DeviceId()); });

		/*
			Info:   OneTouch Menu Line 00 =    Label Aux1
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 =  Current Label 
			Info:   OneTouch Menu Line 03 =       Aux1      
			Info:   OneTouch Menu Line 04 =                
			Info:   OneTouch Menu Line 05 = General Labels >
			Info:   OneTouch Menu Line 06 = Light   Labels >
			Info:   OneTouch Menu Line 07 = Wtrfall Labels >
			Info:   OneTouch Menu Line 08 = Custom  Label  >
			Info:   OneTouch Menu Line 09 =
			Info:   OneTouch Menu Line 10 =
			Info:   OneTouch Menu Line 11 =           
		*/

		const auto aux_main_label = Utility::TrimWhitespace(page[0].Text);
		const auto aux_custom_label = Utility::TrimWhitespace(page[3].Text);

		static const boost::regex pattern("(Label) (Aux(\\s?[B-D][1-8]|\\s?[1-7]))");
		boost::smatch matches;

		if (aux_custom_label.empty())
		{
			LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): Custom auxillary label was not set; cannot continue", DeviceId()); });
		}
		else if (!boost::regex_search(aux_main_label, matches, pattern) || matches.size() < 3)
		{
			LogDebug(Channel::Devices, [this, &page]() { return std::format("OneTouch ({}): Failed to parse the row text looking for an auxillary id; text was {}", DeviceId(), Utility::TrimWhitespace(page[0].Text)); });
		}
		else if (auto aux_id = Auxillaries::ParseAuxId(matches[2].str()); !aux_id.has_value())
		{
			LogDebug(Channel::Devices, [this, &matches]() { return std::format("OneTouch ({}): Failed to generate the id for Auxillary Device given string {}", DeviceId(), matches[2].str()); });
		}
		else if (!Auxillaries::AuxillaryModelSpan::FromDataHub(*m_DataHub).Contains(aux_id.value()))
		{
			// The Label Aux menu offers a labelling slot for every aux the PROTOCOL can name,
			// not only the relays this panel has, so landing on one proves nothing about
			// existence. Never let a label page mint a device the model cannot have.
			LogDebug(Channel::Devices, [this, &aux_id]() { return std::format("OneTouch ({}): Ignoring label page for {}; the detected panel model has no such relay", DeviceId(), magic_enum::enum_name(aux_id.value())); });
		}
		else if ((nullptr != m_PreferencesHub) && Auxillaries::IsForcedAbsent(aux_id.value(), m_PreferencesHub->AuxPresenceOverrides))
		{
			// An operator-forced Absent override must survive the next wire event too, otherwise
			// it flip-flops back the moment this label page is next visited.
			LogDebug(Channel::Devices, [this, &aux_id]() { return std::format("OneTouch ({}): Ignoring label page for {}; forced absent by operator override", DeviceId(), magic_enum::enum_name(aux_id.value())); });

			if (auto existing = m_DataHub->Devices.FindById(Auxillaries::AuxStableId(aux_id.value())); nullptr != existing)
			{
				m_DataHub->Devices.Remove(existing);
			}
		}
		else
		{
			std::shared_ptr<Kernel::AuxillaryDevice> aux_ptr(nullptr);
			bool newly_created = false;

			// Reconcile by the stable id derived from the aux id: matches a cache-restored
			// placeholder or a device already discovered via the Equipment On/Off page.
			if (auto existing = m_DataHub->Devices.FindById(Auxillaries::AuxStableId(aux_id.value())); nullptr != existing)
			{
				aux_ptr = existing;
			}
			else if (auto temp_ptr = Factory::JandyAuxillaryFactory::Instance().SerialAdapterDevice_CreateDevice(aux_id.value()); !temp_ptr.has_value())
			{
				LogDebug(Channel::Devices, [this, &aux_id]() { return std::format("OneTouch ({}): Failed to create a new Auxillary Device for aux id: {}", DeviceId(), magic_enum::enum_name(aux_id.value())); });
			}
			else
			{
				aux_ptr = temp_ptr.value();
				newly_created = true;
			}

			if (nullptr == aux_ptr)
			{
				LogDebug(Channel::Devices, [this, &aux_id]() { return std::format("OneTouch ({}): Failed to find the Auxillary Device for aux id: {}; cannot set custom label", DeviceId(), magic_enum::enum_name(aux_id.value())); });
			}
			else
			{
				// Grant the aux identity to a cache-restored placeholder (which lacks it), then
				// apply the custom label.
				Auxillaries::EnsureAuxIdentity(aux_ptr, aux_id.value());
				aux_ptr->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::LabelTrait{}, aux_custom_label);

				// A real custom label on this menu is wire/configuration evidence the aux exists --
				// clear any "synthesized by a forced-present operator override, not yet
				// independently confirmed" marker so the slot now reads as detected.
				aux_ptr->AuxillaryTraits.Set(Auxillaries::SynthesizedTrait{}, false);

				// If this device was newly created (not found in graph), add it now
				if (newly_created)
				{
					LogDebug(Channel::Devices, [this, &aux_custom_label, &aux_id]() { return std::format("OneTouch ({}): Adding newly created Auxillary Device with custom label '{}' for aux id: {}", DeviceId(), aux_custom_label, magic_enum::enum_name(aux_id.value())); });
					m_DataHub->Devices.Add(aux_ptr);
				}

				// Drop any legacy placeholder for this aux now superseded by this device
				// (one-time cleanup when upgrading from a pre-stable-id cache).
				Auxillaries::RemoveOrphanAuxPlaceholders(m_DataHub->Devices, aux_id.value(), aux_ptr);
				Auxillaries::RemovePumpsNamedLikeAux(m_DataHub->Devices, aux_ptr);
			}
		}
	}

	void OneTouchScraper::PageProcessor_MoreOneTouch([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_MoreOneTouch invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_SetPoolHeat([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_SetPoolHeat invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_SetSpaHeat([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_SetSpaHeat invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_Program(const Utility::ScreenDataPage& page)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_Program", std::source_location::current());

		LogDebug(Channel::Devices, [this]() { return std::format("OneTouch ({}): OneTouch device is processing a PageProcessor_Program page.", DeviceId()); });

		/*
			Per-equipment Program DETAIL page (the page to parse):

			Info:   OneTouch Menu Line 00 =    Filter Pump      <- target (equipment name)
			Info:   OneTouch Menu Line 01 =
			Info:   OneTouch Menu Line 02 =     Pgm 1 of 1      <- program index / count
			Info:   OneTouch Menu Line 03 =  ON      11:00 AM
			Info:   OneTouch Menu Line 04 =  OFF      2:00 PM
			Info:   OneTouch Menu Line 05 =  All Days
			Info:   OneTouch Menu Line 06 =
			Info:   OneTouch Menu Line 07 =
			Info:   OneTouch Menu Line 08 =
			Info:   OneTouch Menu Line 09 =  Add      Program
			Info:   OneTouch Menu Line 10 =  Delete   Program
			Info:   OneTouch Menu Line 11 =  Change   Program

			An equipment with no programs shows "No Programs" instead of the Pgm/ON/OFF/days
			rows; its entries are then dropped. A malformed page changes nothing.
		*/

		PublishControllerSchedules(page);
	}

	void OneTouchScraper::PublishControllerSchedules(const Utility::ScreenDataPage& page)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PublishControllerSchedules", std::source_location::current());

		if (nullptr == m_ControllerScheduleStore)
		{
			// No sink registered (e.g. a passive/test rig) - nothing to publish to.
			return;
		}

		// A program page shows only the name, so for a name that several entries share it does not say
		// which one it belongs to. Leave those to the read of the whole list.
		if (m_HoldProgramUpdates || IsDuplicateProgramTarget(OneTouch::LineText(page, 0)))
		{
			return;
		}

		int program_index = 1;
		int program_count = 1;
		if (OneTouch::IsNoProgramsPage(page))
		{
			const std::string target = OneTouch::LineText(page, 0);
			ForgetControllerSchedulesAbove(target, 0);
			RepublishControllerSchedules(target, nullptr, 0);
			return;
		}

		const auto parsed = OneTouch::ParseProgramDetailPage(page, &program_index, &program_count);
		if (!parsed.has_value())
		{
			// Not a program-detail page, or a malformed render. Leave the snapshot untouched.
			LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): Program page carried no parseable program; snapshot unchanged", DeviceId()); });
			return;
		}

		LogInfo(Channel::Devices, [this, &parsed, &program_index, &program_count]() { return std::format("OneTouch ({}): parsed program '{}' (Pgm {} of {})",
			DeviceId(), parsed->target, program_index, program_count); });

		// The OneTouch shows one program per page, so accumulate across visits keyed by
		// (target, program-index); revisiting a page updates its entry in place.
		m_ControllerSchedules[std::make_pair(parsed->target, program_index)] = parsed.value();
		ForgetControllerSchedulesAbove(parsed->target, program_count);
		RepublishControllerSchedules(parsed->target, &parsed.value(), program_count);
	}

	bool OneTouchScraper::IsDuplicateProgramTarget(std::string_view target) const
	{
		return std::ranges::any_of(m_DuplicateProgramTargets, [&target](const std::string& name) { return OneTouch::EqualsCaseInsensitive(name, target); });
	}

	void OneTouchScraper::PublishProgramList(const OneTouch::ProgramList& list)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PublishProgramList", std::source_location::current());

		m_DuplicateProgramTargets = list.duplicate_targets;
		m_ControllerSchedules.clear();

		if (nullptr == m_ControllerScheduleStore)
		{
			return;
		}

		std::vector<Scheduling::ControllerSchedule> programs;
		for (auto program : list.programs)
		{
			int slot = 1;
			while (m_ControllerSchedules.contains({ program.target, slot })) { ++slot; }
			m_ControllerSchedules.emplace(std::pair{ program.target, slot }, program);

			program.id = std::format("onetouch-{}-{}", program.target, slot);
			program.name = program.target;
			program.group = list.group;
			programs.push_back(std::move(program));
		}

		LogInfo(Channel::Devices, [this, &programs, &list]() { return std::format("OneTouch ({}): read {} controller program(s) from group '{}'", DeviceId(), programs.size(), list.group); });
		m_ControllerScheduleStore->Replace(Scheduling::ControllerScheduleStatus::Available, std::move(programs), list.group, list.unread);
	}

	void OneTouchScraper::ForgetControllerSchedulesAbove(const std::string& target, int keep_count)
	{
		std::erase_if(m_ControllerSchedules, [&target, &keep_count](const auto& entry)
			{
				return (entry.first.first == target) && (entry.first.second > keep_count);
			});
	}

	void OneTouchScraper::RepublishControllerSchedules(const std::string& target, const Scheduling::ControllerSchedule* on_screen, int count)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::RepublishControllerSchedules", std::source_location::current());

		// The OneTouch does not show the program group on these pages, so label the entries with the
		// group the snapshot was read from, if another panel has read one.
		const std::string group = m_ControllerScheduleStore->ActiveGroup();

		std::vector<Scheduling::ControllerSchedule> known;
		for (const auto& [entry_key, schedule] : m_ControllerSchedules)
		{
			if (entry_key.first != target)
			{
				continue;
			}

			auto entry = schedule;
			entry.group = group;
			entry.id = std::format("onetouch-{}-{}", entry_key.first, entry_key.second);   // stable per slot
			entry.name = entry.target;
			known.push_back(std::move(entry));
		}

		m_ControllerScheduleStore->UpdateTarget(target, on_screen, static_cast<std::size_t>(std::max(count, 0)), std::move(known));
	}

	void OneTouchScraper::PageProcessor_DisplayLight([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_DisplayLight invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_Lockouts([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_Lockouts invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_PasswordSettings([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_PasswordSettings invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_ProgramGroup([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_ProgramGroup invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_GeneralLabels([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_GeneralLabels invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_LightLabels([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_LightLabels invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_WaterfallLabels([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_WaterfallLabels invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_CustomLabel([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_CustomLabel invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_EnterPassword([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_EnterPassword invoked", DeviceId()); });
	}

	void OneTouchScraper::PageProcessor_HelpKeys([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, [this]() { return std::format("OneTouch ({}): PageProcessor_HelpKeys invoked", DeviceId()); });
	}

}
// namespace AqualinkAutomate::Devices
