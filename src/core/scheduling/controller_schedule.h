#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace AqualinkAutomate::Scheduling
{

	// Source-level availability of the controller's internal schedule set. The
	// controller's schedules (timers/programs that turn equipment on/off) are not
	// observable from the passive RS-485 stream; they are read by navigating the
	// OneTouch / IAQ "Program" menu pages. Until a capture of those pages has been
	// decoded the parser is a no-op, so the store reports PendingCapture rather
	// than asserting "no schedules exist".
	enum class ControllerScheduleStatus : std::uint8_t
	{
		Available,        // schedules parsed from the controller and listed below
		PendingCapture,   // a capable device is present but the parser is not wired yet
		Unsupported,      // no device that exposes a schedule menu is present
	};

	std::string_view ControllerScheduleStatusToString(ControllerScheduleStatus status);

	// One controller-resident program entry, modelled as a SPAN: equipment
	// `target` is held ON from on-time to off-time on the selected days. This is a
	// deliberately different shape from the app-side Schedule (a point action) so
	// the unified UI can normalise both onto one timeline. The entry is read-only
	// for now; `id` is a stable identifier derived from the source page slot so the
	// UI can key rows without a server-assigned uuid.
	struct ControllerSchedule
	{
		std::string id;
		std::string name;
		std::string target;             // equipment / circuit label the program drives
		std::string group;              // program group this entry belongs to ("A"/"B" or a custom label)
		bool enabled{ true };
		std::uint8_t days_of_week{ 0 }; // bitmask, bit0 = Monday .. bit6 = Sunday
		int on_hour{ 0 };               // 0..23 (local wall-clock)
		int on_minute{ 0 };             // 0..59
		int off_hour{ 0 };
		int off_minute{ 0 };
	};

	// Serialise one span to the wire shape (times as "HH:MM").
	nlohmann::json ToJson(const ControllerSchedule& schedule);

	// Parse + validate a controller-program request body (as POSTed to
	// /api/controller/schedules): { target, days_of_week, on_local "HH:MM",
	// off_local "HH:MM", name?, group? }. Returns std::nullopt and sets `error` on
	// any invalid field (missing/empty target, out-of-range days, bad time). id is
	// left empty and enabled defaults true. (Named distinctly from the app-schedule
	// FromJson, which shares the (json, error) signature.)
	std::optional<ControllerSchedule> ControllerScheduleFromJson(const nlohmann::json& json, std::string& error);

	// A filtration run is a program of a filter pump that the user marked in the app. The schedules file
	// keeps the marks between the app schedules, as {"filtration_run": <program>}.
	nlohmann::json FiltrationRunToJson(const ControllerSchedule& program);
	bool IsFiltrationRunEntry(const nlohmann::json& entry);
	std::optional<ControllerSchedule> FiltrationRunFromJson(const nlohmann::json& entry, std::string& error);

	// Do two entries describe the same controller program: same equipment (ignoring case), days and
	// on/off times? A controller gives its programs no identity beyond these fields.
	bool IsSameProgram(const ControllerSchedule& a, const ControllerSchedule& b);

	//=========================================================================
	// ControllerScheduleStore — the latest snapshot of the controller's internal
	// schedules.
	//
	// Populated by the OneTouch/IAQ Program page processors once a capture has
	// been decoded (see PageProcessor_Program). Read by the read-only
	// /api/controller/schedules route. The store always exists so the route can
	// report a status; before any parse it holds PendingCapture and an empty list.
	//
	// Lives on the single application thread — unsynchronised by design.
	//=========================================================================
	class ControllerScheduleStore
	{
	public:
		ControllerScheduleStore() = default;

		ControllerScheduleStatus Status() const { return m_Status; }
		const std::vector<ControllerSchedule>& List() const { return m_Schedules; }

		// The program group the snapshot was read from ("A"/"B" or a custom label).
		// Only the currently-active group's programs are observable on the wire, so
		// this identifies which group the listed schedules belong to (empty until a
		// schedule page has been parsed).
		const std::string& ActiveGroup() const { return m_ActiveGroup; }

		// Counts the panel readings published so far, so a client can tell that a requested re-read has
		// finished even when it found the same programs.
		std::uint64_t Revision() const { return m_Revision; }

		// Replace the snapshot (called by the page processor after a successful
		// parse). Setting Available with the parsed spans, or Unsupported when the
		// present device is known not to expose a schedule menu. active_group names
		// the program group the spans were read from; unread is how many more programs the
		// panel holds than it could show.
		void Replace(ControllerScheduleStatus status, std::vector<ControllerSchedule> schedules, std::string active_group = {}, int unread = 0)
		{
			m_Status = status;
			m_Schedules = std::move(schedules);
			m_ActiveGroup = std::move(active_group);
			m_Unread = unread;
			NotifyChanged();
		}

		// Programs of the active group that the last full read could not show (0 = the list is complete).
		int Unread() const { return m_Unread; }

		// Update one equipment's programs, leaving the rest of the snapshot alone (for a panel that
		// shows one program at a time). `on_screen` is the program just seen, or nullptr when the
		// equipment has none; `count` is how many the panel says the equipment has; `known` is every
		// program the caller has seen for it. If the snapshot already holds `count` programs for the
		// equipment and `on_screen` is one of them it is kept, so a full list read by another panel
		// is not replaced by a partial one.
		void UpdateTarget(const std::string& target, const ControllerSchedule* on_screen, std::size_t count, std::vector<ControllerSchedule> known);

		// Does the controller switch the active program group by date? Empty until a panel has shown
		// its Program Group page.
		std::optional<bool> AutoSwitch() const { return m_AutoSwitch; }
		void SetAutoSwitch(std::optional<bool> enabled) { m_AutoSwitch = enabled; }

		// Called after every snapshot update (Replace / UpdateTarget). One handler; the last one wins.
		void OnChanged(std::function<void()> handler) { m_OnChanged = std::move(handler); }

	private:
		void NotifyChanged()
		{
			++m_Revision;
			if (m_OnChanged) { m_OnChanged(); }
		}

	private:
		ControllerScheduleStatus m_Status{ ControllerScheduleStatus::PendingCapture };
		std::vector<ControllerSchedule> m_Schedules;
		std::string m_ActiveGroup;
		std::uint64_t m_Revision{ 0 };
		std::optional<bool> m_AutoSwitch;
		int m_Unread{ 0 };
		std::function<void()> m_OnChanged;
	};

}
// namespace AqualinkAutomate::Scheduling
