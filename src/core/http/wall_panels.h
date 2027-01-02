#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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
	// The list is in memory, because each panel reports again after a restart.
	//=========================================================================
	class WallPanels
	{
	public:
		using Clock = std::chrono::system_clock;

		// A panel reports two times a minute.
		static constexpr std::chrono::seconds ONLINE{ 150 };
		// After this time nobody waits for the upgrade any more, so it must not start.
		static constexpr std::chrono::minutes REQUEST_LIFETIME{ 10 };
		static constexpr std::chrono::hours FORGET{ 24 };
		static constexpr std::size_t MAX_PANELS{ 16 };

		struct Report
		{
			std::string Id{};
			std::string Name{};     // The label of the key of the panel. Empty without a login.
			std::string PeerIp{};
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
		};

		enum class Asked { Accepted, Unknown, Offline };

	public:
		explicit WallPanels(std::function<Clock::time_point()> now = []() { return Clock::now(); });

		// True if the values have the form that a panel sends.
		[[nodiscard]] static bool IsValid(const Report& report);

		// Keep the report. Returns the request that waits for this panel. False when the list is full.
		[[nodiscard]] bool Update(Report report, std::optional<Request>& waiting);

		[[nodiscard]] Asked Ask(std::string_view panel_id, std::string version);

		[[nodiscard]] std::vector<Panel> List();
		[[nodiscard]] bool IsOnline(const Panel& panel) const;
		[[nodiscard]] std::chrono::seconds SinceSeen(const Panel& panel) const;

	private:
		void RemoveExpired();

	private:
		std::function<Clock::time_point()> m_Now;
		std::vector<Panel> m_Panels{};
		std::uint64_t m_LastRequest{ 0 };
	};

}
// namespace AqualinkAutomate::HTTP
