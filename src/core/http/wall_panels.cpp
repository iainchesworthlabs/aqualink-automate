#include <algorithm>
#include <array>
#include <exception>
#include <format>
#include <utility>

#include <nlohmann/json.hpp>

#include "auth/auth_store_file.h"
#include "http/wall_panels.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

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

		// For the log, for example "Wall panel 'Gym' at 192.0.2.10".
		std::string Describe(const WallPanels::Panel& panel)
		{
			const auto& name = panel.Name.empty() ? panel.Last.Name : panel.Name;
			return name.empty() ? std::format("Wall panel at {}", panel.Last.PeerIp) : std::format("Wall panel '{}' at {}", name, panel.Last.PeerIp);
		}

		std::int64_t ToUnix(WallPanels::Clock::time_point time)
		{
			return std::chrono::duration_cast<std::chrono::seconds>(time.time_since_epoch()).count();
		}
	}
	// unnamed namespace

	WallPanels::WallPanels(std::filesystem::path file, std::function<Clock::time_point()> now) :
		m_File(std::move(file)),
		m_Now(std::move(now))
	{
		Load();
	}

	bool WallPanels::IsValid(const Report& report)
	{
		return (ID_LENGTH == report.Id.size()) && HasOnly(report.Id, HEX_DIGITS)
			&& !report.Version.empty() && HasOnly(report.Version, VERSION_CHARACTERS)
			&& std::ranges::contains(PHASES, std::string_view{ report.Phase })
			&& HasOnly(report.Problem, PROBLEM_CHARACTERS)
			&& (report.Percent <= 100)
			&& (("panel" == report.Kind) || ("browser" == report.Kind))
			&& HasOnly(report.Handled, DIGITS);
	}

	bool WallPanels::Update(Report report, std::optional<Request>& waiting)
	{
		RemoveExpired();
		waiting.reset();

		auto panel = Position(report.Id);
		const bool is_new = (m_Panels.end() == panel);
		if (is_new)
		{
			if (m_Panels.size() >= MAX_PANELS)
			{
				return false;
			}
			panel = m_Panels.emplace(m_Panels.end());
		}

		const bool came_back = is_new || !IsOnline(*panel);
		const bool has_changed = is_new || (panel->Last.PeerIp != report.PeerIp) || (panel->Last.Version != report.Version)
			|| (panel->Last.KeyId != report.KeyId) || (panel->Last.Name != report.Name);

		panel->Last = std::move(report);
		panel->Seen = m_Now();
		panel->WasOnline = true;

		// Not for the usual reports, which come two times a minute.
		if (came_back || has_changed)
		{
			LogInfo(Channel::Web, [&panel]
			{
				return std::format("{} is connected (version {}{})", Describe(*panel), panel->Last.Version, panel->Locked ? ", locked" : "");
			});
		}
		if (has_changed || ((panel->Seen - m_Saved) >= SAVE_SEEN))
		{
			Save();
		}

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

		const auto panel = Position(panel_id);
		if (m_Panels.end() == panel)
		{
			return Asked::Unknown;
		}
		if ("panel" != panel->Last.Kind)
		{
			return Asked::NoUpgrade;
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

	std::optional<WallPanels::Panel> WallPanels::Find(std::string_view panel_id)
	{
		const auto panel = Position(panel_id);
		return (m_Panels.end() == panel) ? std::nullopt : std::optional<Panel>{ *panel };
	}

	bool WallPanels::Change(std::string_view panel_id, std::optional<std::string> name, std::optional<bool> locked)
	{
		const auto panel = Position(panel_id);
		if (m_Panels.end() == panel)
		{
			return false;
		}

		if (name.has_value())
		{
			panel->Name = *std::move(name);
		}
		if (locked.has_value() && (*locked != panel->Locked))
		{
			panel->Locked = *locked;
			LogInfo(Channel::Web, [&panel] { return std::format("{} is now {}", Describe(*panel), panel->Locked ? "locked" : "unlocked"); });
		}

		Save();
		return true;
	}

	bool WallPanels::Remove(std::string_view panel_id)
	{
		const auto panel = Position(panel_id);
		if (m_Panels.end() == panel)
		{
			return false;
		}

		LogInfo(Channel::Web, [&panel] { return std::format("{} was removed from the list", Describe(*panel)); });
		m_Panels.erase(panel);
		Save();
		return true;
	}

	bool WallPanels::IsLocked(const Auth::Subject& subject, std::string_view peer_ip) const
	{
		using enum Auth::SubjectProvider;

		return std::ranges::any_of(m_Panels, [&](const Panel& panel)
		{
			if (!panel.Locked)
			{
				return false;
			}
			if (ApiKey == subject.Provider)
			{
				return !panel.Last.KeyId.empty() && (panel.Last.KeyId == subject.Id);
			}
			// A person who signs in at the panel with their own account has their own access.
			return ((Anonymous == subject.Provider) || (KioskPin == subject.Provider)) && !peer_ip.empty() && (panel.Last.PeerIp == peer_ip);
		});
	}

	bool WallPanels::IsOnline(const Panel& panel) const
	{
		return (m_Now() - panel.Seen) <= ONLINE;
	}

	std::chrono::seconds WallPanels::SinceSeen(const Panel& panel) const
	{
		return std::max(std::chrono::seconds{ 0 }, std::chrono::duration_cast<std::chrono::seconds>(m_Now() - panel.Seen));
	}

	std::vector<WallPanels::Panel>::iterator WallPanels::Position(std::string_view panel_id)
	{
		return std::ranges::find(m_Panels, panel_id, [](const Panel& known) -> std::string_view { return known.Last.Id; });
	}

	void WallPanels::RemoveExpired()
	{
		const auto now = m_Now();
		std::erase_if(m_Panels, [now](const Panel& panel) { return panel.Name.empty() && !panel.Locked && ((now - panel.Seen) > FORGET); });

		for (auto& panel : m_Panels)
		{
			if (panel.WasOnline && !IsOnline(panel))
			{
				panel.WasOnline = false;
				LogInfo(Channel::Web, [&panel] { return std::format("{} does not report any more", Describe(panel)); });
			}
			if (panel.Waiting.has_value() && (now >= panel.Waiting->Expires))
			{
				panel.Waiting.reset();
			}
		}
	}

	void WallPanels::Load()
	{
		if (m_File.empty())
		{
			return;
		}

		try
		{
			const auto document = Auth::LoadAuthStoreFile(m_File);
			if (!document.has_value())
			{
				return;
			}

			for (const auto& item : document->value("panels", nlohmann::json::array()))
			{
				Panel panel;
				panel.Last.Id = item.at("id").get<std::string>();
				panel.Last.Name = item.value("key_name", "");
				panel.Last.PeerIp = item.value("peer_ip", "");
				panel.Last.KeyId = item.value("key_id", "");
				panel.Last.Kind = item.value("kind", "panel");
				panel.Last.Version = item.value("version", "");
				panel.Last.Phase = "idle";
				panel.Seen = Clock::time_point{ std::chrono::seconds{ item.value("seen_unix", std::int64_t{ 0 }) } };
				panel.Name = item.value("name", "");
				panel.Locked = item.value("locked", false);

				if (IsValid(panel.Last) && (m_Panels.size() < MAX_PANELS))
				{
					m_Panels.push_back(std::move(panel));
				}
			}
		}
		catch (const std::exception& ex)
		{
			// The panels report again, but the names and the locks are lost.
			LogError(Channel::Web, [&ex] { return std::format("Cannot read the list of the wall panels, so no panel is locked: {}", ex.what()); });
		}
	}

	void WallPanels::Save()
	{
		m_Saved = m_Now();
		if (m_File.empty())
		{
			return;
		}

		auto panels = nlohmann::json::array();
		for (const auto& panel : m_Panels)
		{
			panels.push_back({
				{ "id", panel.Last.Id },
				{ "key_name", panel.Last.Name },
				{ "peer_ip", panel.Last.PeerIp },
				{ "key_id", panel.Last.KeyId },
				{ "kind", panel.Last.Kind },
				{ "version", panel.Last.Version },
				{ "seen_unix", ToUnix(panel.Seen) },
				{ "name", panel.Name },
				{ "locked", panel.Locked },
			});
		}

		try
		{
			Auth::SaveAuthStoreFile(m_File, nlohmann::json{ { "panels", std::move(panels) } });
		}
		catch (const std::exception& ex)
		{
			LogWarning(Channel::Web, [&ex] { return std::format("Cannot save the list of the wall panels: {}", ex.what()); });
		}
	}

}
// namespace AqualinkAutomate::HTTP
