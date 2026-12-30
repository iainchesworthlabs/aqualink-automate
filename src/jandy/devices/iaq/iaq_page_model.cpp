#include "devices/iaq/iaq_page_model.h"

#include <string>
#include <string_view>

#include "utility/string_manipulation.h"

namespace AqualinkAutomate::Devices::IAQ
{

	namespace
	{
		// The second line of a home-page button: nothing, a state, or a level.
		bool IsButtonState(std::string_view text)
		{
			return text.empty() || ("ON" == text) || ("OFF" == text) || ("ENA" == text) || ("***" == text) || (text.ends_with('%') && !text.contains(' '));
		}
	}
	// unnamed namespace

	void PageModel::UpsertButton(uint8_t index, std::string name, Messages::ButtonStatuses status)
	{
		++m_ButtonsReceived;
		m_Buttons[index] = PageButtonInfo{ std::move(name), status, m_PagesStarted };
	}

	std::optional<uint8_t> PageModel::FindButtonByLabel(const std::string& label) const
	{
		const std::string target{ Utility::TrimWhitespace(label) };
		if (target.empty())
		{
			return std::nullopt;
		}

		// A home-page button shows its state after the name (e.g. "Pool LightON"). Only a state can
		// follow the name: "Spa" is not "Spa Heat".
		std::optional<uint8_t> found;
		for (const auto& [index, info] : m_Buttons)
		{
			const std::string name{ Utility::TrimWhitespace(info.name) };
			if (!name.starts_with(target) || !IsButtonState(Utility::TrimWhitespace(name.substr(target.size()))))
			{
				continue;
			}
			if (found.has_value())
			{
				return std::nullopt;   // two buttons with this name
			}
			found = index;
		}

		return found;
	}

	void PageModel::OnPageStart(uint8_t id)
	{
		m_PageId = id;
		++m_PagesStarted;
		m_PageComplete = false;

		// A fresh page invalidates any accumulated Schedule-list title/rows and the
		// device-picker rows the schedule writer reads.
		m_Title.clear();
		m_ScheduleRows.clear();
		m_DevicePickerRows.clear();
	}

}
// namespace AqualinkAutomate::Devices::IAQ
