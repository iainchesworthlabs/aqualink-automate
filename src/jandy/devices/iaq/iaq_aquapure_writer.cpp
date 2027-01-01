#include "devices/iaq/iaq_aquapure_writer.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <system_error>

#include <magic_enum/magic_enum.hpp>

#include "devices/iaq/iaq_command_sink.h"
#include "devices/iaq/iaq_page_model.h"
#include "devices/jandy_device_types.h"
#include "formatters/jandy_device_formatters.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "utility/string_manipulation.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices::IAQ
{

	namespace
	{
		// AqualinkTouch (0x33) UI command bytes. These ride the 0x33 poll-ACK channel.
		//
		// 0x02 is the panel's single "Menu / Back" key -- the SAME physical button, whose meaning
		// depends on the screen it is pressed from (menu when at home, back when in a sub-page).
		// That is precisely why every hop below re-reads the page id instead of assuming where a
		// press landed. Cross-checked against AqualinkD's KEY_IAQTCH_MENU (source/iaqtouch.h).
		constexpr uint8_t IAQ_CMD_MENU_OR_BACK{ 0x02 };

		// The panel goes to the home page. A real iAqualink sends it when its session starts. From a
		// page of the menu, 0x02 only opens the menu again (seen on a REV T panel).
		constexpr uint8_t IAQ_CMD_HOME{ 0x01 };
		constexpr uint8_t IAQ_CMD_PAGE_BUTTON_BASE{ 0x11 };   // press on-screen PageButton index N -> 0x11 + N
		constexpr uint8_t IAQ_CMD_SUBMIT_VALUE{ 0x80 };       // submit the armed control-data value
		constexpr uint8_t IAQ_CMD_DWELL{ 0x00 };              // send nothing this poll

		// Page ids. HOME/MENU are already validated in-repo (the spa-switch writer walks them) and
		// match AqualinkD's IAQ_PAGE_HOME / IAQ_PAGE_MENU. SET_SWG is AqualinkD's IAQ_PAGE_SET_SWG;
		// no capture here contains it yet, hence the label-driven, fail-safe navigation.
		constexpr uint8_t IAQ_PAGE_HOME{ 0x01 };
		constexpr uint8_t IAQ_PAGE_MENU{ 0x0f };
		constexpr uint8_t IAQ_PAGE_SET_SWG{ 0x30 };

		// The control-data value is sent as ASCII "<field><value>". The field is chosen by the
		// button pressed, NOT by this prefix (verified for the Set Temperature page against
		// iaq_aux_setpoint.cap, and matching AqualinkD, whose control frame carries a literal 0x31).
		constexpr char IAQ_CONTROL_FIELD_PREFIX{ '1' };

		constexpr int IAQ_AQUAPURE_STEP{ 5 };                 // the panel can round the output to steps of 5%
		constexpr uint32_t IAQ_AQUAPURE_SETTLE_POLLS{ 4 };    // the most polls to wait for the result of a command
		constexpr uint32_t IAQ_AQUAPURE_MAX_UNWIND{ 6 };      // bounded Menu/Back presses on the way to the menu
		constexpr uint32_t IAQ_AQUAPURE_MAX_HOME_ATTEMPTS{ 2 };   // the panel sends nothing for 1.5 s at each new page
		constexpr uint32_t IAQ_AQUAPURE_POLL_LIMIT{ 200 };    // overall backstop (abandon the goal)

		// Opening AquaPure from the menu. CONFIRMED on a live bus (captures/chlorinator_rs485.cap,
		// an iAqualink module driving a real RS-8 Combo): 0x02 -> PageStart 0x0f, then 0x19 ->
		// PageStart 0x30. AqualinkD hardcodes the same key.
		//
		// This one hop CANNOT be label-driven, because the menu page advertises no buttons at all
		// -- the master sends PageStart(0x0f) immediately followed by PageEnd, with no PageButton
		// frames in between. So the index is pressed blind; what makes that safe is that arrival
		// on page 0x30 is VERIFIED afterwards, and a panel that does not land there is reported as
		// having no route rather than being pressed at repeatedly.
		constexpr uint8_t IAQ_CMD_MENU_TO_AQUAPURE{ 0x19 };
		constexpr uint32_t IAQ_AQUAPURE_MAX_MENU_ATTEMPTS{ 2 };

		// If a panel DOES advertise its menu buttons, prefer the labelled entry over the blind
		// index -- strictly better where it is available, and free where it is not.
		constexpr std::array<std::string_view, 3> AQUAPURE_MENU_LABELS{ "AquaPure", "Aqua Pure", "Chlorinator" };

		// Case-insensitive substring search over a button's on-screen name. Button names carry a
		// trailing status suffix ("Pool Light" + "ON"), so an exact match is never safe here.
		bool NameContains(std::string_view name, std::string_view needle)
		{
			if (needle.empty() || (needle.size() > name.size()))
			{
				return false;
			}

			const auto ascii_tolower = [](char c) -> char { return ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c; };
			const auto it = std::ranges::search(name, needle,
				[&ascii_tolower](char lhs, char rhs) { return ascii_tolower(lhs) == ascii_tolower(rhs); }).begin();

			return it != name.end();
		}

		// Index of the first on-screen button whose name contains `needle`.
		std::optional<uint8_t> FindButtonContaining(const PageModel& page, std::string_view needle)
		{
			for (const auto& [index, info] : page.Buttons())
			{
				if (NameContains(Utility::TrimWhitespace(info.name), needle))
				{
					return index;
				}
			}

			return std::nullopt;
		}

		uint8_t PressCommandFor(uint8_t button_index)
		{
			return static_cast<uint8_t>(IAQ_CMD_PAGE_BUTTON_BASE + button_index);
		}
	}
	// unnamed namespace

	Capabilities::ActuationResult AquaPureWriter::Arm(Goal&& goal, bool emulation_active, bool channel_busy,
		const JandyDeviceType& device_id)
	{
		// Only an actively-emulating panel transmits. Accepting while passive (or presence-suppressed
		// because a real AqualinkTouch answered at this address) would strand the goal AND stop the
		// dispatcher trying the next capable controller, so the command would silently do nothing.
		if (!emulation_active)
		{
			LogWarning(Channel::Devices, [&device_id]() { return std::format("IAQ ({}): Not actively emulating - cannot drive the AquaPure page", device_id); });
			return Capabilities::ActuationResult::NotSupported;
		}

		// One goal at a time on the shared panel UI: a second walk would fight the first for the
		// single command channel and could submit a value on the wrong screen. This is transient
		// (the in-flight goal WILL finish), so it is reported as Busy rather than NotSupported --
		// the dispatcher surfaces that distinctly so a caller retrying moments later is told to
		// try again shortly instead of being given a hard "no capable controller" failure.
		if (m_Pending.has_value() || channel_busy)
		{
			LogWarning(Channel::Devices, [&device_id]() { return std::format("IAQ ({}): Busy - rejecting AquaPure write", device_id); });
			return Capabilities::ActuationResult::Busy;
		}

		// Already positively established that this panel's menu has no AquaPure entry: refuse so the
		// dispatcher falls back to a controller that reaches the setting by menu crawl.
		if (m_RouteUnavailable)
		{
			LogWarning(Channel::Devices, [&device_id]() { return std::format("IAQ ({}): This panel's menu has no AquaPure entry - deferring to another controller", device_id); });
			return Capabilities::ActuationResult::MappingFailed;
		}

		LogInfo(Channel::Devices, [&device_id, &goal]() { return std::format("IAQ ({}): Queued {}", device_id, goal.desc); });

		m_Pending = std::move(goal);
		m_Phase = Phase::Navigate;
		m_PollCount = 0;
		m_SettleCount = 0;
		m_UnwindCount = 0;
		m_MenuAttempts = 0;
		m_HomeAttempts = 0;
		m_FieldSelected = false;
		m_ShownValue.reset();
		m_HasRetried = false;

		return Capabilities::ActuationResult::Accepted;
	}

	Capabilities::ActuationResult AquaPureWriter::QueuePercentage(uint8_t percentage, Kernel::BodyOfWaterIds body,
		bool emulation_active, bool channel_busy, const JandyDeviceType& device_id)
	{
		if (percentage > 100)
		{
			return Capabilities::ActuationResult::InvalidValue;
		}

		// Only the two bodies the AquaPure page actually has rows for are addressable.
		if ((body != Kernel::BodyOfWaterIds::Pool) && (body != Kernel::BodyOfWaterIds::Spa))
		{
			return Capabilities::ActuationResult::InvalidValue;
		}

		Goal goal;
		goal.is_boost = false;
		goal.percentage = percentage;
		goal.body = body;
		goal.desc = std::format("chlorinator {} output -> {}%", magic_enum::enum_name(body), percentage);

		return Arm(std::move(goal), emulation_active, channel_busy, device_id);
	}

	Capabilities::ActuationResult AquaPureWriter::QueueBoost(bool enable, bool emulation_active, bool channel_busy,
		const JandyDeviceType& device_id)
	{
		Goal goal;
		goal.is_boost = true;
		goal.boost_enable = enable;
		goal.desc = std::format("chlorinator boost {}", enable ? "on" : "off");

		return Arm(std::move(goal), emulation_active, channel_busy, device_id);
	}

	void AquaPureWriter::ObserveMenuPage(const PageModel& page)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AquaPureWriter::ObserveMenuPage", std::source_location::current());

		if (IAQ_PAGE_MENU != page.PageId())
		{
			return;
		}

		// The menu renders its full button list, so a miss here is meaningful -- but only once the
		// page actually has buttons (a freshly-started page has none yet).
		if (page.Buttons().empty())
		{
			return;
		}

		for (const auto& label : AQUAPURE_MENU_LABELS)
		{
			if (auto index = FindButtonContaining(page, label); index.has_value())
			{
				m_MenuAquaPureIndex = index;
				m_RouteUnavailable = false;
				return;
			}
		}

		m_MenuAquaPureIndex.reset();
	}

	void AquaPureWriter::IssueAndSettle(const PageModel& page, ICommandSink& sink, uint8_t cmd, Expect expect)
	{
		sink.IssueCommand(cmd);
		m_SettleCount = IAQ_AQUAPURE_SETTLE_POLLS;
		m_Expect = expect;
		m_PagesBefore = page.PagesStarted();
		m_ButtonsBefore = page.ButtonsReceived();
	}

	bool AquaPureWriter::HasSettled(const PageModel& page, const ICommandSink& sink) const
	{
		// The master still has to collect the value. A key press now can make it drop the value.
		if ((Phase::ReturnHome == m_Phase) && sink.IsBusy())
		{
			return false;
		}

		const bool has_result = (Expect::NewPage == m_Expect)
			? ((page.PagesStarted() != m_PagesBefore) && page.IsComplete())
			: (page.ButtonsReceived() != m_ButtonsBefore);

		return has_result || (0 == m_SettleCount);
	}

	void AquaPureWriter::Cancel(ICommandSink& sink, const JandyDeviceType& device_id)
	{
		if (m_Pending.has_value())
		{
			const Goal goal = m_Pending.value();
			FinishGoal(sink, false, goal, device_id);
		}
	}

	void AquaPureWriter::FinishGoal(ICommandSink& sink, bool ok, const Goal& goal, const JandyDeviceType& device_id)
	{
		if (ok) { LogInfo(Channel::Devices, [&device_id, &goal]() { return std::format("IAQ ({}): {} completed", device_id, goal.desc); }); }
		else    { LogWarning(Channel::Devices, [&device_id, &goal]() { return std::format("IAQ ({}): {} abandoned", device_id, goal.desc); }); }

		sink.IssueCommand(IAQ_CMD_DWELL);
		sink.GoalFinished(ok);
		m_Pending.reset();
		m_ShownValue.reset();
		m_HasRetried = false;
		m_Phase = Phase::Navigate;
		m_SettleCount = 0;
		m_UnwindCount = 0;
		m_MenuAttempts = 0;
		m_HomeAttempts = 0;
		m_FieldSelected = false;
	}

	void AquaPureWriter::StepNavigate(const PageModel& page, ICommandSink& sink, const JandyDeviceType& device_id)
	{
		switch (page.PageId())
		{
		case IAQ_PAGE_SET_SWG:
			m_Phase = Phase::SelectField;   // arrived; act next poll
			m_UnwindCount = 0;
			return;

		case IAQ_PAGE_MENU:
		{
			// Prefer a labelled menu entry if this panel advertises one; otherwise use the
			// confirmed key. Either way we are about to leave the menu, so bound the attempts:
			// still being here after pressing means the press did not open AquaPure.
			ObserveMenuPage(page);

			if (m_MenuAttempts++ >= IAQ_AQUAPURE_MAX_MENU_ATTEMPTS)
			{
				// Pressed and stayed on the menu: this panel has no reachable AquaPure page.
				// Latch it so every later request refuses up-front and the dispatcher uses the
				// OneTouch menu-crawl instead of walking here again each time.
				LogWarning(Channel::Devices, [&device_id]() { return std::format("IAQ ({}): The panel menu did not open an AquaPure page; the chlorinator cannot be set through the iAQ on this system", device_id); });
				m_RouteUnavailable = true;
				m_Phase = Phase::Failed;
				return;
			}

			const auto command = m_MenuAquaPureIndex.has_value()
				? PressCommandFor(m_MenuAquaPureIndex.value())
				: IAQ_CMD_MENU_TO_AQUAPURE;

			IssueAndSettle(page, sink, command, Expect::NewPage);
			return;
		}

		case IAQ_PAGE_HOME:
		default:
			// Home (or an unknown sub-page): press Menu/Back to move toward the menu. Bounded,
			// because on some screens this key backs out rather than opening the menu.
			if (m_UnwindCount++ >= IAQ_AQUAPURE_MAX_UNWIND)
			{
				LogWarning(Channel::Devices, [&device_id, &page]() { return std::format("IAQ ({}): Could not reach the panel menu (stuck on page 0x{:02x})", device_id, page.PageId()); });
				m_Phase = Phase::Failed;
				return;
			}

			IssueAndSettle(page, sink, IAQ_CMD_MENU_OR_BACK, Expect::NewPage);
			return;
		}
	}

	void AquaPureWriter::StepSelectField(const PageModel& page, ICommandSink& sink, const Goal& goal,
		const JandyDeviceType& device_id)
	{
		if (IAQ_PAGE_SET_SWG != page.PageId())
		{
			m_Phase = Phase::Navigate;   // lost the page; re-navigate
			return;
		}

		if (page.Buttons().empty())
		{
			sink.IssueCommand(IAQ_CMD_DWELL);   // still rendering
			return;
		}

		// Resolve the target row BY LABEL on the page that owns it. For an output change that is the
		// body being chlorinated; for boost it is the Quick Boost control (whose single press
		// toggles). Mirrors AqualinkD's iaqtFindButtonByLabel("Pool"/"Spa"/"Quick Boost").
		std::optional<uint8_t> index;
		if (goal.is_boost)
		{
			index = FindButtonContaining(page, "Boost");
		}
		else
		{
			// Rows are labelled with their body AND current value ("Pool 40%" / "Spa 70%"), which
			// is why this matches on CONTAINS. No cross-body fallback: silently writing the pool
			// setpoint when the spa was asked for would be worse than refusing, because the two
			// are independent and the caller would never know it hit the wrong one.
			index = FindButtonContaining(page, (Kernel::BodyOfWaterIds::Spa == goal.body) ? "Spa" : "Pool");
		}

		if (!index.has_value())
		{
			LogWarning(Channel::Devices, [&device_id, &goal]() { return std::format("IAQ ({}): The AquaPure page has no row matching {}; not guessing a button", device_id, goal.desc); });
			m_Phase = Phase::Failed;
			return;
		}

		IssueAndSettle(page, sink, PressCommandFor(index.value()), Expect::ButtonUpdate);
		m_FieldSelected = true;
		m_Phase = goal.is_boost ? Phase::ReturnHome : Phase::Submit;
	}

	void AquaPureWriter::StepSubmit(const PageModel& page, ICommandSink& sink, const Goal& goal)
	{
		if (IAQ_PAGE_SET_SWG != page.PageId())
		{
			m_Phase = Phase::Navigate;   // lost the page before submitting; start over rather than
			m_FieldSelected = false;     // firing a value into whatever is on screen now
			return;
		}

		// Absolute value -- this is what makes the iAQ path fast: the OneTouch equivalent can only
		// step 5% per key press. The value rides the control-data handshake the master opens after
		// the submit command.
		sink.ArmControlValue(std::format("{}{}", IAQ_CONTROL_FIELD_PREFIX, goal.percentage));
		IssueAndSettle(page, sink, IAQ_CMD_SUBMIT_VALUE, Expect::ButtonUpdate);
		m_Phase = Phase::ReturnHome;
	}

	void AquaPureWriter::ReadShownValue(const PageModel& page, const ICommandSink& sink, const Goal& goal)
	{
		// The panel sends the row again ("Pool 70%") when it has taken the value. The app then leaves
		// the page, so nothing repeats this while the cell is idle.
		if (goal.is_boost || (IAQ_PAGE_SET_SWG != page.PageId()) || (Expect::ButtonUpdate != m_Expect) || sink.IsBusy() || (page.ButtonsReceived() == m_ButtonsBefore))
		{
			return;
		}

		const auto index = FindButtonContaining(page, (Kernel::BodyOfWaterIds::Spa == goal.body) ? "Spa" : "Pool");
		if (!index.has_value())
		{
			return;
		}

		const auto text = Utility::TrimWhitespace(page.Buttons().at(index.value()).name);
		const auto start = text.find_last_of(' ');
		if ((std::string::npos == start) || !text.ends_with('%'))
		{
			return;
		}

		uint8_t percentage{ 0 };
		const auto* first = text.data() + start + 1;
		const auto* last = text.data() + text.size() - 1;
		if (const auto [end, error] = std::from_chars(first, last, percentage); (std::errc{} == error) && (last == end))
		{
			m_ShownValue = percentage;
		}
	}

	bool AquaPureWriter::IsOtherValueShown(const Goal& goal) const
	{
		return m_ShownValue.has_value() && (std::abs(static_cast<int>(m_ShownValue.value()) - static_cast<int>(goal.percentage)) >= IAQ_AQUAPURE_STEP);
	}

	void AquaPureWriter::StepReturnHome(const PageModel& page, ICommandSink& sink, const Goal& goal,
		const JandyDeviceType& device_id)
	{
		// The value is absolute, so it is safe to send it again.
		if (IsOtherValueShown(goal) && !m_HasRetried && (IAQ_PAGE_SET_SWG == page.PageId()))
		{
			LogWarning(Channel::Devices, [&device_id, &goal, this]() { return std::format("IAQ ({}): The panel shows {}% after {}; trying once more", device_id, m_ShownValue.value(), goal.desc); });
			m_HasRetried = true;
			m_ShownValue.reset();
			m_FieldSelected = false;
			m_Phase = Phase::SelectField;
			return;
		}

		// Leave the panel back at home. This is not cosmetic: the live page model is what
		// DeviceActuator resolves aux buttons against, so parking on a settings page would break
		// the next equipment toggle.
		if (IAQ_PAGE_HOME == page.PageId())
		{
			FinishGoal(sink, /*ok=*/!IsOtherValueShown(goal), goal, device_id);
			m_Phase = Phase::Done;
			return;
		}

		if (m_HomeAttempts++ >= IAQ_AQUAPURE_MAX_HOME_ATTEMPTS)
		{
			// The value was already submitted, so only the tidy-up failed. Stop pressing keys.
			FinishGoal(sink, /*ok=*/!IsOtherValueShown(goal), goal, device_id);
			m_Phase = Phase::Done;
			return;
		}

		IssueAndSettle(page, sink, IAQ_CMD_HOME, Expect::NewPage);
	}

	void AquaPureWriter::ProcessStep(const PageModel& page, ICommandSink& sink, const JandyDeviceType& device_id)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("AquaPureWriter::ProcessStep", std::source_location::current());

		if (!m_Pending.has_value())
		{
			return;
		}

		// Overall backstop: never hold the command channel forever.
		if (m_PollCount++ > IAQ_AQUAPURE_POLL_LIMIT)
		{
			const Goal goal = m_Pending.value();
			FinishGoal(sink, /*ok=*/false, goal, device_id);
			return;
		}

		if (Phase::ReturnHome == m_Phase)
		{
			ReadShownValue(page, sink, m_Pending.value());
		}

		// Wait for the result of the last command.
		if (!HasSettled(page, sink))
		{
			m_SettleCount -= (m_SettleCount > 0) ? 1 : 0;
			sink.IssueCommand(IAQ_CMD_DWELL);
			return;
		}

		m_SettleCount = 0;

		const Goal goal = m_Pending.value();

		using enum Phase;
		switch (m_Phase)
		{
		case Navigate:
			StepNavigate(page, sink, device_id);
			break;

		case SelectField:
			StepSelectField(page, sink, goal, device_id);
			break;

		case Submit:
			StepSubmit(page, sink, goal);
			break;

		case ReturnHome:
			StepReturnHome(page, sink, goal, device_id);
			break;

		case Done:
			FinishGoal(sink, /*ok=*/true, goal, device_id);
			break;

		case Failed:
		default:
			FinishGoal(sink, /*ok=*/false, goal, device_id);
			break;
		}
	}

}
// namespace AqualinkAutomate::Devices::IAQ
