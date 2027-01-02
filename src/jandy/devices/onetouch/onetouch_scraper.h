#pragma once

#include <array>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "devices/jandy_device_types.h"
#include "devices/onetouch/onetouch_program_reader.h"
#include "formatters/jandy_device_formatters.h"  // std::formatter<JandyDeviceType> for the "OneTouch ({})", DeviceId() logs
#include "kernel/data_hub.h"
#include "kernel/preferences_hub.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "scheduling/controller_schedule.h"
#include "utility/screen_data_page.h"
#include "utility/screen_data_page_processor.h"
#include "utility/string_conversion/auxillary_state_string_converter.h"

namespace AqualinkAutomate::Devices
{

	// Read path of the OneTouch controller: the page + status processors that turn a
	// reconstructed menu screen into DataHub state, split out of OneTouchDevice so the
	// (screen -> DataHub) transforms live in one focused, separately-testable collaborator.
	//
	// OneTouchDevice owns one instance and registers its processors (via MakeProcessors) into
	// the Screen capability; each processor closure is bound to this object. The scraper also
	// owns the controller-schedule accumulation, because the OneTouch shows ONE Program per
	// per-equipment detail page and the snapshot is folded together across page visits.
	//
	// It borrows (shared_ptr) the same DataHub and ControllerScheduleStore the device resolved
	// from the HubLocator, and a handle to the device id purely for log context.
	class OneTouchScraper
	{
	public:
		// Set AquaPure page layout (verified vs onetouch_chlorinator.cap): "Set Pool to:" is on
		// line 3, "Set Spa to:" on line 4. Public because the value editor (OneTouchDevice) drives
		// the same Pool row when setting the chlorinator %.
		inline static constexpr uint8_t SETAQUAPURE_POOL_LINE{ 3 };
		inline static constexpr uint8_t SETAQUAPURE_SPA_LINE{ 4 };

		OneTouchScraper(
			std::shared_ptr<Devices::JandyDeviceType> device_id,
			std::shared_ptr<Kernel::DataHub> data_hub,
			std::shared_ptr<Scheduling::ControllerScheduleStore> schedule_store,
			std::shared_ptr<Kernel::PreferencesHub> preferences_hub = nullptr);

		// While a read of all programs walks the menu it owns the program snapshot: the pages it
		// passes are not published one by one.
		void HoldProgramUpdates(bool hold) { m_HoldProgramUpdates = hold; }
		bool IsHoldingProgramUpdates() const { return m_HoldProgramUpdates; }

		// Publish the result of a read of all programs, in place of everything known before.
		void PublishProgramList(const OneTouch::ProgramList& list);

		// Has any panel already read the whole list? (Only a full read says which group it is from.)
		bool HasFullProgramList() const { return (nullptr != m_ControllerScheduleStore) && !m_ControllerScheduleStore->ActiveGroup().empty(); }

		// Did the last read find this name more than once on the panel's equipment list?
		bool IsDuplicateProgramTarget(std::string_view target) const;

		// The full set of page processors bound to this scraper, ready to hand to
		// Screen::PageProcessors() from the OneTouchDevice constructor.
		std::list<Utility::ScreenDataPage_Processor> MakeProcessors();

	private:
		// Device id for log context. Mirrors OneTouchDevice::DeviceId() so the moved processor
		// bodies (which log "OneTouch ({})", DeviceId()) read unchanged.
		const Devices::JandyDeviceType& DeviceId() const { return *m_DeviceId; }

		// Page processors (screen -> DataHub). One per navigable page; several are log-only stubs
		// kept so the page stays registered and therefore detectable/navigable.
		void PageProcessor_System(const Utility::ScreenDataPage& page) const;
		void PageProcessor_Service(const Utility::ScreenDataPage& page) const;
		void PageProcessor_PumpRemainsOn(const Utility::ScreenDataPage& page) const;
		void PageProcessor_TimeOut(const Utility::ScreenDataPage& page) const;
		void PageProcessor_OneTouch(const Utility::ScreenDataPage& page) const;
		void PageProcessor_EquipmentOnOff(const Utility::ScreenDataPage& page);
		void PageProcessor_EquipmentStatus(const Utility::ScreenDataPage& page);
		void PageProcessor_SelectSpeed(const Utility::ScreenDataPage& page) const;
		void PageProcessor_MenuHelp(const Utility::ScreenDataPage& page) const;
		void PageProcessor_HelpSubmenu(const Utility::ScreenDataPage& page) const;
		void PageProcessor_SetTemperature(const Utility::ScreenDataPage& page) const;
		void PageProcessor_SetTime(const Utility::ScreenDataPage& page) const;
		void PageProcessor_SystemSetup(const Utility::ScreenDataPage& page) const;
		void PageProcessor_FreezeProtect(const Utility::ScreenDataPage& page) const;
		void PageProcessor_Boost(const Utility::ScreenDataPage& page) const;
		void PageProcessor_SetAquapure(const Utility::ScreenDataPage& page) const;
		void PageProcessor_Version(const Utility::ScreenDataPage& page);
		void PageProcessor_DiagnosticsSensors(const Utility::ScreenDataPage& page) const;
		void PageProcessor_DiagnosticsRemotes(const Utility::ScreenDataPage& page) const;
		void PageProcessor_DiagnosticsErrors(const Utility::ScreenDataPage& page) const;
		void PageProcessor_LabelAuxList(const Utility::ScreenDataPage& page) const;
		void PageProcessor_LabelAux(const Utility::ScreenDataPage& page) const;
		void PageProcessor_MoreOneTouch(const Utility::ScreenDataPage& page) const;
		void PageProcessor_SetPoolHeat(const Utility::ScreenDataPage& page) const;
		void PageProcessor_SetSpaHeat(const Utility::ScreenDataPage& page) const;
		void PageProcessor_Program(const Utility::ScreenDataPage& page);
		void PageProcessor_DisplayLight(const Utility::ScreenDataPage& page) const;
		void PageProcessor_Lockouts(const Utility::ScreenDataPage& page) const;
		void PageProcessor_PasswordSettings(const Utility::ScreenDataPage& page) const;
		void PageProcessor_ProgramGroup(const Utility::ScreenDataPage& page) const;
		void PageProcessor_GeneralLabels(const Utility::ScreenDataPage& page) const;
		void PageProcessor_LightLabels(const Utility::ScreenDataPage& page) const;
		void PageProcessor_WaterfallLabels(const Utility::ScreenDataPage& page) const;
		void PageProcessor_CustomLabel(const Utility::ScreenDataPage& page) const;
		void PageProcessor_EnterPassword(const Utility::ScreenDataPage& page) const;
		void PageProcessor_HelpKeys(const Utility::ScreenDataPage& page) const;
		void PageProcessor_SpaSwitch(const Utility::ScreenDataPage& page) const;
		void PageProcessor_SpaLink(const Utility::ScreenDataPage& page) const;
		void PageProcessor_StartUp(const Utility::ScreenDataPage& page);

		static constexpr uint32_t HINT_COUNT{ 2 };
		using HintArrayType = std::array<unsigned char, HINT_COUNT>;

		bool StatusProcessor_ShouldSkipLineProcessing(const HintArrayType& hint_array, const std::string_view line_to_process);
		void StatusProcessor_FilterPump(const Utility::ScreenDataPage& page, const uint8_t line_id);
		void StatusProcessor_BodyPump(const Utility::ScreenDataPage& page, const uint8_t line_id);
		void StatusProcessor_PoolHeat(const Utility::ScreenDataPage& page, const uint8_t line_id);
		void StatusProcessor_SpaHeat(const Utility::ScreenDataPage& page, const uint8_t line_id);
		void StatusProcessor_SolarHeat(const Utility::ScreenDataPage& page, const uint8_t line_id);
		void StatusProcessor_HeatPump(const Utility::ScreenDataPage& page, const uint8_t line_id);
		void StatusProcessor_Chiller(const Utility::ScreenDataPage& page, const uint8_t line_id);
		void StatusProcessor_AquaPurePercentage(const Utility::ScreenDataPage& page, const uint8_t line_id);
		void StatusProcessor_SaltLevelPPM(const Utility::ScreenDataPage& page, const uint8_t line_id);
		void StatusProcessor_CheckAquaPure(const Utility::ScreenDataPage& page, const uint8_t line_id);

		// Turn off the pump and heaters that have left the Equipment Status pages. Run after the
		// line processors, which mark what the page does list.
		void TurnOffUnlistedEquipment(const Utility::ScreenDataPage& page);

		// Shared decode for the two pages carrying the panel identity + pool configuration (the
		// cold-start splash and the REV page); builds the bodies of water via
		// DataHub::ApplyPoolConfiguration so both call sites stay consistent.
		void DecodePanelConfiguration(const Utility::ScreenDataPage& page) const;
		void SetPanelConfiguration(const std::string& model_number, const std::string& panel_type, const std::string& fw_revision) const;

		// Fold a just-completed Program detail page into m_ControllerSchedules and republish the
		// snapshot. The page also says how many programs the equipment has, so entries beyond that
		// count (or all of them, on a "No Programs" page) are dropped.
		void PublishControllerSchedules(const Utility::ScreenDataPage& page);

		// Drop the equipment's entries whose program index is above keep_count (0 = drop them all).
		void ForgetControllerSchedulesAbove(const std::string& target, int keep_count);

		// Push one equipment's entries to the shared store, leaving other equipment alone.
		void RepublishControllerSchedules(const std::string& target, const Scheduling::ControllerSchedule* on_screen, int count);

		// On the Equipment On/Off page: if new_device carries a stable aux id AND a device with
		// that id already exists in the graph, reconcile onto the existing device in place
		// (grant identity, copy status, prune legacy placeholders) and return true so the caller
		// skips adding a duplicate. Returns false when there is no existing device to reconcile.
		bool ReconcileExistingEquipmentAux(const std::shared_ptr<Kernel::AuxillaryDevice>& new_device) const;

		// The Equipment ON/OFF page shows a relay only by its name, and that can be "Booster Pump".
		// Update the relay with that name. Returns false when no relay has it.
		bool UpdateAuxNamedLikePump(const std::shared_ptr<Kernel::AuxillaryDevice>& new_device) const;

		// Take the level of a dimmer from its row on the Equipment ON/OFF page. The panel shows the
		// level in place of ON, so a row with ON is a relay.
		void UpdateDimmerLevel(const Utility::AuxillaryStateStringConverter& row) const;

		// Update a pump or heater that is already in the device graph from its row on the
		// Equipment ON/OFF page. Returns false when it is not in the graph yet.
		bool UpdateExistingPumpOrHeater(const std::shared_ptr<Kernel::AuxillaryDevice>& new_device);

	private:
		std::shared_ptr<Devices::JandyDeviceType> m_DeviceId;
		std::shared_ptr<Kernel::DataHub> m_DataHub;

		// TryFind'd by the owning OneTouchDevice; optional (nullptr on a minimal test rig),
		// null-checked wherever consulted. Carries the operator's aux presence overrides.
		std::shared_ptr<Kernel::PreferencesHub> m_PreferencesHub;

		// Read-only sink for the controller's internal schedules parsed off the per-equipment
		// Program detail pages (the /api/controller/schedules source). Null on a passive/test rig.
		std::shared_ptr<Scheduling::ControllerScheduleStore> m_ControllerScheduleStore;

		// Accumulator keyed by (target, program-index): the OneTouch shows one program per detail
		// page, so each visit adds/updates its entry and that equipment's entries are republished.
		std::map<std::pair<std::string, int>, Scheduling::ControllerSchedule> m_ControllerSchedules;

		bool m_HoldProgramUpdates{ false };
		std::set<std::string, std::less<>> m_DuplicateProgramTargets;

		// Equipment Status lists only what is on, and the panel spreads the list over pages that it
		// shows in turn. One page without a line therefore says nothing; the same page coming round
		// this many times, with the line on none of the pages between, means the equipment is off.
		// (While the pump ran in our recordings, no page without it came round even twice.)
		static constexpr uint32_t UNLISTED_PAGE_REPEATS{ 3 };

		struct EquipmentListing
		{
			bool OnThisPage{ false };
			std::map<std::string, uint32_t> PagesWithoutIt{};    // Page text -> times shown since last listed.
		};

		// Pump and heaters that Equipment Status currently lists, by device label.
		std::map<std::string, EquipmentListing> m_ListedEquipment;
	};

}
// namespace AqualinkAutomate::Devices
