#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <iterator>
#include <source_location>
#include <utility>

#include <openssl/crypto.h>
#include <openssl/rand.h>

#include "auth/panel_pairing.h"
#include "exceptions/exception_auth_storeerror.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::Auth
{

	namespace
	{
		constexpr std::size_t REQUEST_ID_BYTES{ 32 };
		constexpr std::uint32_t CODE_COUNT{ 1'000'000 };

		template<std::size_t COUNT>
		std::array<std::uint8_t, COUNT> RandomBytes()
		{
			std::array<std::uint8_t, COUNT> bytes{};
			if (1 != RAND_bytes(bytes.data(), static_cast<int>(bytes.size())))
			{
				throw Exceptions::Auth_StoreError("OpenSSL RAND_bytes failed while starting a panel pairing");
			}
			return bytes;
		}

		std::string RandomRequestId()
		{
			std::string id;
			for (const auto byte : RandomBytes<REQUEST_ID_BYTES>())
			{
				std::format_to(std::back_inserter(id), "{:02x}", byte);
			}
			return id;
		}

		std::string RandomCode()
		{
			std::uint32_t value{ 0 };
			for (const auto byte : RandomBytes<sizeof(value)>())
			{
				value = (value << 8) | byte;
			}
			return std::format("{:06}", value % CODE_COUNT);
		}

		bool SameSecret(std::string_view left, std::string_view right)
		{
			return (left.size() == right.size()) && (0 == CRYPTO_memcmp(left.data(), right.data(), left.size()));
		}
	}
	// unnamed namespace

	PanelPairing::PanelPairing(Config config) :
		m_Config(std::move(config))
	{
	}

	std::optional<PanelPairing::Started> PanelPairing::Start(std::string peer_ip)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("PanelPairing::Start", std::source_location::current());

		RemoveExpired();
		std::erase_if(m_Requests, [&peer_ip](const auto& request) { return !request.Approved.has_value() && (request.PeerIp == peer_ip); });

		if (m_Requests.size() >= m_Config.MaxRequests)
		{
			return std::nullopt;
		}

		// An administrator selects a request by its code, so two must never be the same.
		auto code = RandomCode();
		while (std::ranges::contains(m_Requests, code, &Request::Code))
		{
			code = RandomCode();
		}

		const auto& request = m_Requests.emplace_back(Request{ .Id = RandomRequestId(), .Code = std::move(code), .PeerIp = std::move(peer_ip), .Expires = m_Config.Now() + m_Config.Lifetime });
		return Started{ .RequestId = request.Id, .Code = request.Code };
	}

	PanelPairing::Claim PanelPairing::Collect(std::string_view request_id)
	{
		RemoveExpired();

		const auto it = std::ranges::find_if(m_Requests, [request_id](const auto& request) { return SameSecret(request.Id, request_id); });
		if (m_Requests.end() == it)
		{
			return {};
		}
		if (!it->Approved.has_value())
		{
			return { .State = ClaimState::Pending };
		}

		Claim claim{ .State = ClaimState::Approved, .Approved = std::move(*it->Approved) };
		m_Requests.erase(it);
		return claim;
	}

	std::vector<PanelPairing::Waiting> PanelPairing::WaitingRequests()
	{
		RemoveExpired();

		std::vector<Waiting> waiting;
		for (const auto& request : m_Requests)
		{
			if (!request.Approved.has_value())
			{
				waiting.push_back({ .Code = request.Code, .PeerIp = request.PeerIp, .ExpiresIn = std::chrono::duration_cast<std::chrono::seconds>(request.Expires - m_Config.Now()) });
			}
		}
		return waiting;
	}

	bool PanelPairing::Approve(std::string_view code, Approval approval)
	{
		const auto it = FindWaiting(code);
		if (m_Requests.end() == it)
		{
			return false;
		}
		it->Approved = std::move(approval);
		return true;
	}

	bool PanelPairing::Refuse(std::string_view code)
	{
		const auto it = FindWaiting(code);
		if (m_Requests.end() == it)
		{
			return false;
		}
		m_Requests.erase(it);
		return true;
	}

	void PanelPairing::RemoveExpired()
	{
		std::erase_if(m_Requests, [now = m_Config.Now()](const auto& request) { return request.Expires <= now; });
	}

	std::vector<PanelPairing::Request>::iterator PanelPairing::FindWaiting(std::string_view code)
	{
		RemoveExpired();
		return std::ranges::find_if(m_Requests, [code](const auto& request) { return !request.Approved.has_value() && (request.Code == code); });
	}

}
// namespace AqualinkAutomate::Auth
