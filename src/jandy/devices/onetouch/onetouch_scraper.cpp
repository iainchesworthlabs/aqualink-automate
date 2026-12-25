#include <format>
#include <functional>
#include <source_location>
#include <utility>

#include "logging/logging.h"
#include "devices/onetouch/onetouch_scraper.h"
#include "utility/jandy_pool_configuration_decoder.h"
#include "utility/string_manipulation.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{

	OneTouchScraper::OneTouchScraper(
		std::shared_ptr<Devices::JandyDeviceType> device_id,
		std::shared_ptr<Kernel::DataHub> data_hub,
		std::shared_ptr<Scheduling::ControllerScheduleStore> schedule_store,
		std::shared_ptr<Kernel::PreferencesHub> preferences_hub) :
		m_DeviceId(std::move(device_id)),
		m_DataHub(std::move(data_hub)),
		m_ControllerScheduleStore(std::move(schedule_store)),
		m_PreferencesHub(std::move(preferences_hub))
	{
	}

	std::list<Utility::ScreenDataPage_Processor> OneTouchScraper::MakeProcessors()
	{
		using enum Utility::ScreenDataPageTypes;

		return {
			Utility::ScreenDataPage_Processor(Page_System, { 9, "Equipment ON/OFF" }, std::bind_front(&OneTouchScraper::PageProcessor_System, this)),
			Utility::ScreenDataPage_Processor(Page_Service, { 3, "Service Mode" }, std::bind_front(&OneTouchScraper::PageProcessor_Service, this)),
			Utility::ScreenDataPage_Processor(Page_TimeOut, { 3, "Timeout Mode" }, std::bind_front(&OneTouchScraper::PageProcessor_TimeOut, this)),
			Utility::ScreenDataPage_Processor(Page_OneTouch, { 11, "System" }, std::bind_front(&OneTouchScraper::PageProcessor_OneTouch, this)),
			Utility::ScreenDataPage_Processor(Page_EquipmentOnOff, { 11, "More" }, std::bind_front(&OneTouchScraper::PageProcessor_EquipmentOnOff, this)),
			Utility::ScreenDataPage_Processor(Page_EquipmentOnOff, { 0, "Filter Pump" }, std::bind_front(&OneTouchScraper::PageProcessor_EquipmentOnOff, this)),
			Utility::ScreenDataPage_Processor(Page_EquipmentStatus, { 0, "EQUIPMENT STATUS" }, std::bind_front(&OneTouchScraper::PageProcessor_EquipmentStatus, this)),
			Utility::ScreenDataPage_Processor(Page_SelectSpeed, { 0, "Select Speed" }, std::bind_front(&OneTouchScraper::PageProcessor_SelectSpeed, this)),
			Utility::ScreenDataPage_Processor(Page_MenuHelp, { 0, "Menu" }, std::bind_front(&OneTouchScraper::PageProcessor_MenuHelp, this)),
			Utility::ScreenDataPage_Processor(Page_HelpSubmenu, { 1, "Keys" }, std::bind_front(&OneTouchScraper::PageProcessor_HelpSubmenu, this)),
			Utility::ScreenDataPage_Processor(Page_SetTemperature, { 0, "Set Temp" }, std::bind_front(&OneTouchScraper::PageProcessor_SetTemperature, this)),
			Utility::ScreenDataPage_Processor(Page_SetTime, { 0, "Set Time" }, std::bind_front(&OneTouchScraper::PageProcessor_SetTime, this)),
			Utility::ScreenDataPage_Processor(Page_SystemSetup, { 0, "System Setup" }, std::bind_front(&OneTouchScraper::PageProcessor_SystemSetup, this)),
			Utility::ScreenDataPage_Processor(Page_FreezeProtect, { 0, "Freeze Protect" }, std::bind_front(&OneTouchScraper::PageProcessor_FreezeProtect, this)),
			Utility::ScreenDataPage_Processor(Page_Boost, { 0, "Boost Pool" }, std::bind_front(&OneTouchScraper::PageProcessor_Boost, this)),
			Utility::ScreenDataPage_Processor(Page_SetAquapure, { 0, "Set AQUAPURE" }, std::bind_front(&OneTouchScraper::PageProcessor_SetAquapure, this)),
			Utility::ScreenDataPage_Processor(Page_Version, { 7, "REV " }, std::bind_front(&OneTouchScraper::PageProcessor_Version, this)),
			Utility::ScreenDataPage_Processor(Page_DiagnosticsSensors, { 6, "Sensors" }, std::bind_front(&OneTouchScraper::PageProcessor_DiagnosticsSensors, this)),
			Utility::ScreenDataPage_Processor(Page_DiagnosticsRemotes, { 0, "Remotes" }, std::bind_front(&OneTouchScraper::PageProcessor_DiagnosticsRemotes, this)),
			Utility::ScreenDataPage_Processor(Page_DiagnosticsErrors, { 0, "Errors" }, std::bind_front(&OneTouchScraper::PageProcessor_DiagnosticsErrors, this)),
			Utility::ScreenDataPage_Processor(Page_LabelAuxList, { 0, "Label Aux" }, std::bind_front(&OneTouchScraper::PageProcessor_LabelAuxList, this)),
			Utility::ScreenDataPage_Processor(Page_LabelAux, { 2, "Current Label" }, std::bind_front(&OneTouchScraper::PageProcessor_LabelAux, this)),
			Utility::ScreenDataPage_Processor(Page_SetPoolHeat, { 0, "Pool Heat" }, std::bind_front(&OneTouchScraper::PageProcessor_SetPoolHeat, this)),
			Utility::ScreenDataPage_Processor(Page_SetSpaHeat, { 0, "Spa Heat" }, std::bind_front(&OneTouchScraper::PageProcessor_SetSpaHeat, this)),
			Utility::ScreenDataPage_Processor(Page_SpaSwitch, { 0, "Spa Switch" }, std::bind_front(&OneTouchScraper::PageProcessor_SpaSwitch, this)),
			Utility::ScreenDataPage_Processor(Page_MoreOneTouch, { 10, "OneTouch ON/OFF" }, std::bind_front(&OneTouchScraper::PageProcessor_MoreOneTouch, this)),
			Utility::ScreenDataPage_Processor(Page_Program, { 0, "Program" }, std::bind_front(&OneTouchScraper::PageProcessor_Program, this)),
			// The per-equipment Program DETAIL page has the EQUIPMENT NAME on line 0 (e.g.
			// "Filter Pump"), NOT "Program", so the { 0, "Program" } matcher above misses it.
			// Detect it by a STABLE row instead: line 2 always carries "Pgm N of M". (Its
			// line-0 name also trips the Page_EquipmentOnOff { 0, "Filter Pump" } matcher, but
			// that processor rejects every detail-page row - none end in ON/OFF/ENA or *** - so it
			// is a harmless no-op while THIS processor does the real parse.)
			Utility::ScreenDataPage_Processor(Page_Program, { 2, "Pgm " }, std::bind_front(&OneTouchScraper::PageProcessor_Program, this)),
			// An equipment with no programs has no "Pgm N of M" row; it shows "No Programs" instead.
			// Route it to the same processor so programs deleted at the panel leave the snapshot.
			Utility::ScreenDataPage_Processor(Page_Program, { 2, "No Programs" }, std::bind_front(&OneTouchScraper::PageProcessor_Program, this)),
			Utility::ScreenDataPage_Processor(Page_Program, { 4, "No Programs" }, std::bind_front(&OneTouchScraper::PageProcessor_Program, this)),
			Utility::ScreenDataPage_Processor(Page_DisplayLight, { 0, "Display Light" }, std::bind_front(&OneTouchScraper::PageProcessor_DisplayLight, this)),
			Utility::ScreenDataPage_Processor(Page_Lockouts, { 0, "Lockout" }, std::bind_front(&OneTouchScraper::PageProcessor_Lockouts, this)),
			Utility::ScreenDataPage_Processor(Page_PasswordSettings, { 0, "Password" }, std::bind_front(&OneTouchScraper::PageProcessor_PasswordSettings, this)),
			Utility::ScreenDataPage_Processor(Page_ProgramGroup, { 0, "Program Group" }, std::bind_front(&OneTouchScraper::PageProcessor_ProgramGroup, this)),
			Utility::ScreenDataPage_Processor(Page_GeneralLabels, { 0, "General" }, std::bind_front(&OneTouchScraper::PageProcessor_GeneralLabels, this)),
			Utility::ScreenDataPage_Processor(Page_LightLabels, { 0, "Light" }, std::bind_front(&OneTouchScraper::PageProcessor_LightLabels, this)),
			Utility::ScreenDataPage_Processor(Page_WaterfallLabels, { 0, "Wtrfall" }, std::bind_front(&OneTouchScraper::PageProcessor_WaterfallLabels, this)),
			Utility::ScreenDataPage_Processor(Page_CustomLabel, { 0, "Custom" }, std::bind_front(&OneTouchScraper::PageProcessor_CustomLabel, this)),
			Utility::ScreenDataPage_Processor(Page_EnterPassword, { 0, "Enter Password" }, std::bind_front(&OneTouchScraper::PageProcessor_EnterPassword, this)),
			Utility::ScreenDataPage_Processor(Page_HelpKeys, { 0, "Key Help" }, std::bind_front(&OneTouchScraper::PageProcessor_HelpKeys, this)),
			Utility::ScreenDataPage_Processor(Page_StartUp, { 5, "-" }, std::bind_front(&OneTouchScraper::PageProcessor_StartUp, this))
		};
	}

	void OneTouchScraper::PageProcessor_HelpSubmenu([[maybe_unused]] const Utility::ScreenDataPage& page) const
	{
		LogTrace(Channel::Devices, std::format("OneTouch ({}): PageProcessor_HelpSubmenu invoked", DeviceId()));
	}

	void OneTouchScraper::PageProcessor_StartUp(const Utility::ScreenDataPage& page)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchScraper::PageProcessor_StartUp", std::source_location::current());

		// The matcher looks only for a "-" on the line of the panel type. Menu text can have one there
		// too, for example "Cover-Pools" when a user scrolls the System Setup page.
		constexpr std::size_t PANEL_TYPE_LINE{ 5 };
		if (const Utility::PoolConfigurationDecoder decoder(Utility::TrimWhitespace(page[PANEL_TYPE_LINE].Text)); Kernel::PoolConfigurations::Unknown == decoder.Configuration())
		{
			LogDebug(Channel::Devices, std::format("OneTouch ({}): Not a cold start splash screen, because it does not show a known panel type", DeviceId()));
			return;
		}

		LogDebug(Channel::Devices, std::format("OneTouch ({}): Processing cold start splash screen", DeviceId()));

		// The splash carries the same model/type/revision + pool configuration as the REV page, so
		// the decode (and body-of-water build) is shared with PageProcessor_Version.
		DecodePanelConfiguration(page);
	}

}
// namespace AqualinkAutomate::Devices
