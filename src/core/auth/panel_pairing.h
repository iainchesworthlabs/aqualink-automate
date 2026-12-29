#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "auth/entitlement.h"
#include "auth/jwt_codec.h"

namespace AqualinkAutomate::Auth
{

	//=========================================================================
	// PanelPairing — lets a wall panel without a keyboard get its own API key.
	//
	// The panel asks for a pairing and shows a short code. An administrator sees
	// the same code in the web UI and approves it. The panel then collects the
	// approval with its request id, a random value that only it knows. The code
	// is not a secret: it only lets the person see that both screens show the
	// same request.
	//
	// Requests live in memory for a short time. The class creates no key itself,
	// so an approval that nobody collects leaves nothing behind.
	//=========================================================================
	class PanelPairing
	{
	public:
		struct Config
		{
			std::chrono::seconds Lifetime{ std::chrono::minutes{ 10 } };
			std::size_t MaxRequests{ 8 };
			JwtCodec::NowFn Now{ []() { return std::chrono::system_clock::now(); } };
		};

		struct Started
		{
			std::string RequestId;
			std::string Code;
		};

		struct Approval
		{
			std::string Label;
			EntitlementSet Entitlements;
			std::string ApprovedBy;
		};

		enum class ClaimState { Unknown, Pending, Approved };

		struct Claim
		{
			ClaimState State{ ClaimState::Unknown };
			Approval Approved{};
		};

		struct Waiting
		{
			std::string Code;
			std::string PeerIp;
			std::chrono::seconds ExpiresIn;
		};

	public:
		explicit PanelPairing(Config config);

		std::chrono::seconds Lifetime() const noexcept { return m_Config.Lifetime; }

		// A new request replaces the one of the same source. Empty when too many wait.
		std::optional<Started> Start(std::string peer_ip);

		// An approved request can be collected one time.
		Claim Collect(std::string_view request_id);

		std::vector<Waiting> WaitingRequests();

		// False when no request with this code waits for a decision.
		bool Approve(std::string_view code, Approval approval);
		bool Refuse(std::string_view code);

	private:
		struct Request
		{
			std::string Id;
			std::string Code;
			std::string PeerIp;
			std::chrono::system_clock::time_point Expires;
			std::optional<Approval> Approved{};
		};

		void RemoveExpired();
		std::vector<Request>::iterator FindWaiting(std::string_view code);

	private:
		Config m_Config;
		std::vector<Request> m_Requests{};
	};

}
// namespace AqualinkAutomate::Auth
