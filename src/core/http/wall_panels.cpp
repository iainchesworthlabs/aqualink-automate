#include <algorithm>
#include <array>
#include <utility>

#include "http/wall_panels.h"

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		constexpr std::size_t ID_LENGTH{ 32 };
		constexpr std::size_t MAX_TEXT{ 64 };
		constexpr std::array<std::string_view, 5> PHASES{ "idle", "looking", "loading", "checking", "restarting" };

		constexpr std::string_view DIGITS{ "0123456789" };
		constexpr std::string_view HEX_DIGITS{ "0123456789abcdef" };
		constexpr std::string_view VERSION_CHARACTERS{ "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.+-" };
		constexpr std::string_view PROBLEM_CHARACTERS{ "abcdefghijklmnopqrstuvwxyz_" };

		bool HasOnly(std::string_view text, std::string_view characters)
		{
			return (text.size() <= MAX_TEXT) && (std::string_view::npos == text.find_first_not_of(characters));
		}
	}
	// unnamed namespace

	WallPanels::WallPanels(std::function<Clock::time_point()> now) :
		m_Now(std::move(now))
	{
	}

	bool WallPanels::IsValid(const Report& report)
	{
		return (ID_LENGTH == report.Id.size()) && HasOnly(report.Id, HEX_DIGITS)
			&& !report.Version.empty() && HasOnly(report.Version, VERSION_CHARACTERS)
			&& std::ranges::contains(PHASES, std::string_view{ report.Phase })
			&& HasOnly(report.Problem, PROBLEM_CHARACTERS)
			&& (report.Percent <= 100)
			&& HasOnly(report.Handled, DIGITS);
	}

	bool WallPanels::Update(Report report, std::optional<Request>& waiting)
	{
		RemoveExpired();
		waiting.reset();

		auto panel = std::ranges::find(m_Panels, report.Id, [](const Panel& known) { return known.Last.Id; });
		if (m_Panels.end() == panel)
		{
			if (m_Panels.size() >= MAX_PANELS)
			{
				return false;
			}
			panel = m_Panels.emplace(m_Panels.end());
		}

		panel->Last = std::move(report);
		panel->Seen = m_Now();

		// Send the request again until the panel says that it has it, because an answer can get lost.
		if (panel->Waiting.has_value() && (panel->Waiting->Id == panel->Last.Handled))
		{
			panel->Waiting.reset();
		}

		waiting = panel->Waiting;
		return true;
	}

	WallPanels::Asked WallPanels::Ask(std::string_view panel_id, std::string version)
	{
		RemoveExpired();

		const auto panel = std::ranges::find(m_Panels, panel_id, [](const Panel& known) -> std::string_view { return known.Last.Id; });
		if (m_Panels.end() == panel)
		{
			return Asked::Unknown;
		}
		if (!IsOnline(*panel))
		{
			return Asked::Offline;
		}

		// The time makes the number different from the numbers before a restart of the application.
		const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(m_Now().time_since_epoch()).count();
		m_LastRequest = std::max(m_LastRequest + 1, static_cast<std::uint64_t>(milliseconds));

		panel->Waiting = Request{ .Id = std::to_string(m_LastRequest), .Version = std::move(version), .Expires = m_Now() + REQUEST_LIFETIME };
		return Asked::Accepted;
	}

	std::vector<WallPanels::Panel> WallPanels::List()
	{
		RemoveExpired();
		return m_Panels;
	}

	bool WallPanels::IsOnline(const Panel& panel) const
	{
		return (m_Now() - panel.Seen) <= ONLINE;
	}

	std::chrono::seconds WallPanels::SinceSeen(const Panel& panel) const
	{
		return std::max(std::chrono::seconds{ 0 }, std::chrono::duration_cast<std::chrono::seconds>(m_Now() - panel.Seen));
	}

	void WallPanels::RemoveExpired()
	{
		const auto now = m_Now();
		std::erase_if(m_Panels, [now](const Panel& panel) { return (now - panel.Seen) > FORGET; });

		for (auto& panel : m_Panels)
		{
			if (panel.Waiting.has_value() && (now >= panel.Waiting->Expires))
			{
				panel.Waiting.reset();
			}
		}
	}

}
// namespace AqualinkAutomate::HTTP
