#include "devices/iaq/iaq_set_point_writer.h"

#include <format>
#include <string_view>
#include <utility>

#include "devices/iaq/iaq_command_sink.h"
#include "devices/iaq/iaq_page_model.h"
#include "devices/jandy_device_types.h"
#include "devices/onetouch/onetouch_screen_reader.h"
#include "formatters/jandy_device_formatters.h"
#include "logging/logging.h"
#include "utility/string_manipulation.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices::IAQ
{

	namespace
	{
		constexpr uint8_t KEY_NOTHING{ 0x00 };
		constexpr uint8_t KEY_HOME{ 0x01 };
		constexpr uint8_t KEY_MENU{ 0x02 };
		constexpr uint8_t KEY_FIRST_BUTTON{ 0x11 };
		constexpr uint8_t KEY_MENU_SET_TEMP{ 0x14 };
		constexpr uint8_t KEY_MENU_SYSTEM_SETUP{ 0x15 };
		constexpr uint8_t KEY_SUBMIT{ 0x80 };

		constexpr uint8_t PAGE_HOME{ 0x01 };
		constexpr uint8_t PAGE_MENU{ 0x0f };
		constexpr uint8_t PAGE_SYSTEM_SETUP{ 0x14 };

		constexpr std::string_view FREEZE_BUTTON{ "Freeze" };
		constexpr std::string_view SECOND_BUTTON{ "Temp2" };

		constexpr char VALUE_PREFIX{ '1' };            // in front of each value that the panel asks for
		constexpr uint32_t WAIT_LIMIT{ 8 };            // polls
		constexpr uint32_t WAIT_WITHOUT_RESULT{ 2 };
		constexpr uint32_t POLL_LIMIT{ 200 };
		constexpr uint32_t KEY_LIMIT{ 14 };            // there and back two times needs 10
		constexpr uint32_t HOME_LIMIT{ 2 };

		// A button of the page that the panel shows now. The panel keeps no buttons from the last page.
		std::optional<uint8_t> FindButton(const PageModel& page, std::string_view name)
		{
			for (const auto& [index, button] : page.Buttons())
			{
				if ((button.page == page.PagesStarted()) && Utility::TrimWhitespace(button.name).starts_with(name))
				{
					return index;
				}
			}
			return std::nullopt;
		}

		std::optional<int> SecondValue(const PageModel& page)
		{
			const auto index = FindButton(page, SECOND_BUTTON);
			return index.has_value() ? SecondPoolDegrees(page.Buttons().at(index.value()).name) : std::nullopt;
		}
	}
	// unnamed namespace

	std::optional<int> SecondPoolDegrees(std::string_view button_name)
	{
		const auto text = Utility::TrimWhitespace(button_name);
		return text.starts_with(SECOND_BUTTON)
			? OneTouch::FirstNumber(std::string_view{ text }.substr(SECOND_BUTTON.size()))
			: std::nullopt;
	}

	Capabilities::ActuationResult SetPointWriter::Queue(Kernel::PanelSetPoint set_point, uint8_t degrees, bool can_transmit, bool channel_busy, const JandyDeviceType& device_id)
	{
		if (!can_transmit)
		{
			return Capabilities::ActuationResult::NotSupported;
		}
		if (m_Goal.has_value() || channel_busy)
		{
			LogWarning(Channel::Devices, std::format("IAQ ({}): Busy; cannot change a set point of the panel", device_id));
			return Capabilities::ActuationResult::Busy;
		}

		*this = SetPointWriter{};
		m_Goal = Goal{ .set_point = set_point, .degrees = degrees, .description = std::format("{} set point -> {}", (Kernel::PanelSetPoint::FreezeProtection == set_point) ? "freeze protection" : "second pool", degrees) };
		LogInfo(Channel::Devices, std::format("IAQ ({}): Queued {}", device_id, m_Goal->description));
		return Capabilities::ActuationResult::Accepted;
	}

	void SetPointWriter::Cancel(ICommandSink& sink, const JandyDeviceType& device_id)
	{
		if (m_Goal.has_value())
		{
			m_Succeeded = false;
			m_ValueShown = false;
			Finish(sink, device_id);
		}
	}

	void SetPointWriter::Press(const PageModel& page, ICommandSink& sink, uint8_t key, bool opens_page)
	{
		sink.IssueCommand(key);
		++m_KeyCount;
		m_OpensPage = opens_page;
		m_WaitCount = WAIT_LIMIT;
		m_PagesBefore = page.PagesStarted();
		m_ButtonsBefore = page.ButtonsReceived();
	}

	bool SetPointWriter::HasSettled(const PageModel& page, const ICommandSink& sink) const
	{
		if (sink.IsBusy())
		{
			return false;   // the panel still has to collect the value
		}
		const bool has_result = m_OpensPage
			? ((page.PagesStarted() != m_PagesBefore) && page.IsComplete())
			: (page.ButtonsReceived() != m_ButtonsBefore);
		return has_result || (0 == m_WaitCount);
	}

	void SetPointWriter::Leave(bool succeeded)
	{
		m_Succeeded = succeeded;
		m_Phase = Phase::ReturnHome;
	}

	void SetPointWriter::Finish(ICommandSink& sink, const JandyDeviceType& device_id)
	{
		if (m_Succeeded)
		{
			LogInfo(Channel::Devices, std::format("IAQ ({}): {} completed", device_id, m_Goal->description));
		}
		else
		{
			LogWarning(Channel::Devices, std::format("IAQ ({}): {} abandoned", device_id, m_Goal->description));
		}

		sink.IssueCommand(KEY_NOTHING);
		m_Goal.reset();
		sink.GoalFinished(m_Succeeded);
		m_ValueShown = false;
	}

	void SetPointWriter::OnValuePage(const PageModel& page, const std::string& first_line, ICommandSink& sink, const JandyDeviceType& device_id)
	{
		const auto shown = IsFreeze() ? OneTouch::FirstNumber(first_line) : SecondValue(page);
		if (!shown.has_value())
		{
			LogWarning(Channel::Devices, std::format("IAQ ({}): The page 0x{:02x} does not show the value, so the app does not change it", device_id, page.PageId()));
			Leave(false);
			return;
		}

		if (shown == m_Goal->degrees)
		{
			m_ValueShown = true;
			Leave(true);
			return;
		}
		if (m_IsSubmitted)
		{
			LogWarning(Channel::Devices, std::format("IAQ ({}): The panel did not accept the value: it shows {}", device_id, shown.value()));
			Leave(false);
			return;
		}

		if (IsFreeze())
		{
			StepSubmit(page, sink);   // the page opens with the field selected
			return;
		}
		Press(page, sink, static_cast<uint8_t>(KEY_FIRST_BUTTON + FindButton(page, SECOND_BUTTON).value()), false);
		m_Phase = Phase::Submit;
	}

	void SetPointWriter::StepNavigate(const PageModel& page, const std::string& first_line, ICommandSink& sink, const JandyDeviceType& device_id)
	{
		if (m_KeyCount >= KEY_LIMIT)
		{
			LogWarning(Channel::Devices, std::format("IAQ ({}): Cannot open the page for the set point; the panel shows page 0x{:02x}", device_id, page.PageId()));
			Leave(false);
			return;
		}

		const auto id = page.PageId();
		if (id == (IsFreeze() ? FREEZE_PROTECTION_PAGE_ID : ONE_BODY_SET_POINTS_PAGE_ID))
		{
			OnValuePage(page, first_line, sink, device_id);
		}
		else if (PAGE_HOME == id)
		{
			Press(page, sink, KEY_MENU, true);
		}
		else if (PAGE_MENU == id)
		{
			Press(page, sink, IsFreeze() ? KEY_MENU_SYSTEM_SETUP : KEY_MENU_SET_TEMP, true);
		}
		else if (const auto button = FindButton(page, FREEZE_BUTTON); IsFreeze() && (PAGE_SYSTEM_SETUP == id) && button.has_value())
		{
			Press(page, sink, static_cast<uint8_t>(KEY_FIRST_BUTTON + button.value()), true);
		}
		else
		{
			Press(page, sink, KEY_HOME, true);
		}
	}

	void SetPointWriter::StepSubmit(const PageModel& page, ICommandSink& sink)
	{
		if (page.PageId() != (IsFreeze() ? FREEZE_PROTECTION_PAGE_ID : ONE_BODY_SET_POINTS_PAGE_ID))
		{
			m_Phase = Phase::Navigate;
			return;
		}
		sink.ArmControlValue(std::format("{}{}", VALUE_PREFIX, m_Goal->degrees));
		Press(page, sink, KEY_SUBMIT, false);
		if (IsFreeze())
		{
			m_WaitCount = WAIT_WITHOUT_RESULT;   // the panel shows nothing new on this page
		}
		m_IsSubmitted = true;
		m_Phase = Phase::Submitted;
	}

	void SetPointWriter::StepSubmitted(const PageModel& page, ICommandSink& sink)
	{
		m_Phase = Phase::Navigate;
		if (IsFreeze())
		{
			Press(page, sink, KEY_HOME, true);   // and open the page again
		}
	}

	void SetPointWriter::ProcessStep(const PageModel& page, const std::string& first_line, ICommandSink& sink, const JandyDeviceType& device_id)
	{
		if (!m_Goal.has_value())
		{
			return;
		}
		if (++m_PollCount > POLL_LIMIT)
		{
			m_Succeeded = false;
			Finish(sink, device_id);
			return;
		}
		if (!HasSettled(page, sink))
		{
			m_WaitCount -= (m_WaitCount > 0) ? 1 : 0;
			sink.IssueCommand(KEY_NOTHING);
			return;
		}

		switch (m_Phase)
		{
		case Phase::Navigate:
			StepNavigate(page, first_line, sink, device_id);
			break;

		case Phase::Submit:
			StepSubmit(page, sink);
			break;

		case Phase::Submitted:
			StepSubmitted(page, sink);
			break;

		case Phase::ReturnHome:
		default:
			// The home page has the buttons that other commands need.
			if ((PAGE_HOME == page.PageId()) || (m_HomeCount++ >= HOME_LIMIT))
			{
				Finish(sink, device_id);
				return;
			}
			Press(page, sink, KEY_HOME, true);
			break;
		}
	}

}
// namespace AqualinkAutomate::Devices::IAQ
