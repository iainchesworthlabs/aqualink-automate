#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "auth/subject.h"

namespace AqualinkAutomate::HTTP
{

	//=========================================================================
	// WallPanels: the wall panels that use this application, and the requests to
	// upgrade them.
	//
	// The application never connects to a panel. Each panel reports its version and
	// gets the request in the answer. It then finds the signed file itself and refuses
	// each version that is not newer than its own.
	//
	// A browser that always shows the dashboard (a tablet, or a computer that starts with
	// Quick Controls) reports too, so that a person can find each screen. Such a screen
	// has no software of its own, so it cannot be asked for an upgrade.
	//
	// A locked panel shows the pool and controls nothing. The lock follows the key of an
	// approved panel. Without a key only the network address identifies a panel, so that
	// lock stops a person at the panel, and not somebody who can change the address.
	//
	// The list, the names and the locks are kept in a file. Without a file they are in memory.
	//=========================================================================
	class WallPanels
	{
	public:
		using Clock = std::chrono::system_clock;

		// A panel reports two times a minute.
		static constexpr std::chrono::seconds ONLINE{ 150 };
		// After this time nobody waits for the upgrade any more, so it must not start.
		static constexpr std::chrono::minutes REQUEST_LIFETIME{ 10 };
		// A panel without a name or a lock leaves the list after this time.
		static constexpr std::chrono::days FORGET{ 30 };
		// The time of the last report is written not more often than this.
		static constexpr std::chrono::hours SAVE_SEEN{ 1 };
		static constexpr std::size_t MAX_PANELS{ 32 };
		static constexpr std::size_t MAX_NAME{ 160 };

		struct Report
		{
			std::string Id{};
			std::string Name{};     // The label of the key of the panel. Empty without a login.
			std::string PeerIp{};
			std::string KeyId{};    // The API key of an approved panel. Empty without one.
			std::string Kind{ "panel" };  // "panel", or "browser" for a screen without its own software.
			std::string Version{};
			std::string Phase{};    // "idle", "looking", "loading", "checking" or "restarting".
			std::string Problem{};  // Why the last upgrade failed. Empty if it did not.
			std::uint32_t Percent{ 0 };
			std::string Handled{};  // The last request that the panel got.
		};

		struct Request
		{
			std::string Id{};
			std::string Version{};
			Clock::time_point Expires{};
		};

		struct Panel
		{
			Report Last{};
			Clock::time_point Seen{};
			std::optional<Request> Waiting{};
			std::string Name{};     // The name that a person gave here. Empty: use the one in Last.
			bool Locked{ false };
			bool WasOnline{ false };  // For one line in the log when the panel goes away.
		};

		enum class Asked { Accepted, Unknown, Offline, NoUpgrade };

	public:
		explicit WallPanels(std::filesystem::path file = {}, std::function<Clock::time_point()> now = []() { return Clock::now(); });

		// True if the values have the form that a panel sends.
		[[nodiscard]] static bool IsValid(const Report& report);

		// Keep the report. Returns the request that waits for this panel. False when the list is full.
		[[nodiscard]] bool Update(Report report, std::optional<Request>& waiting);

		[[nodiscard]] Asked Ask(std::string_view panel_id, std::string version);

		[[nodiscard]] std::vector<Panel> List();

		// Call this from time to time, so that the log shows when a panel goes away.
		void Poll() { RemoveExpired(); }
		[[nodiscard]] std::optional<Panel> Find(std::string_view panel_id);

		// Give the panel a name, or lock or unlock it. False when it is not in the list.
		bool Change(std::string_view panel_id, std::optional<std::string> name, std::optional<bool> locked);
		bool Remove(std::string_view panel_id);

		// True when a request of this subject from this address comes from a locked panel.
		[[nodiscard]] bool IsLocked(const Auth::Subject& subject, std::string_view peer_ip) const;

		[[nodiscard]] bool IsOnline(const Panel& panel) const;
		[[nodiscard]] std::chrono::seconds SinceSeen(const Panel& panel) const;

	private:
		std::vector<Panel>::iterator Position(std::string_view panel_id);
		void RemoveExpired();
		void Load();
		void Save();

	private:
		std::filesystem::path m_File;
		std::function<Clock::time_point()> m_Now;
		Clock::time_point m_Saved{};
		std::vector<Panel> m_Panels{};
		std::uint64_t m_LastRequest{ 0 };
	};

}
// namespace AqualinkAutomate::HTTP
