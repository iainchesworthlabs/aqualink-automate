#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <chrono>
#include <string>

#include "auth/entitlement.h"
#include "auth/panel_pairing.h"

using namespace AqualinkAutomate;
using namespace std::chrono_literals;

namespace
{
	using ClaimState = Auth::PanelPairing::ClaimState;

	struct PanelPairingFixture
	{
		Auth::PanelPairing::Approval MakeApproval()
		{
			return { .Label = "Gym panel", .Entitlements = Auth::EntitlementSet::Parse({ "equipment.view" }), .ApprovedBy = "admin-1" };
		}

		std::chrono::system_clock::time_point Now{ std::chrono::sys_days{ std::chrono::year{ 2026 } / 1 / 1 } };
		Auth::PanelPairing Pairing{ { .Lifetime = 10min, .MaxRequests = 2, .Now = [this]() { return Now; } } };
	};
}
// unnamed namespace

BOOST_AUTO_TEST_SUITE(TestSuite_PanelPairing)

BOOST_FIXTURE_TEST_CASE(Test_PanelPairing_ApprovedRequestIsCollectedOnce, PanelPairingFixture)
{
	const auto started = Pairing.Start("192.168.1.20");
	BOOST_REQUIRE(started.has_value());
	BOOST_CHECK_EQUAL(started->Code.size(), 6);
	BOOST_CHECK(std::ranges::all_of(started->Code, [](char c) { return ('0' <= c) && (c <= '9'); }));

	BOOST_CHECK(ClaimState::Pending == Pairing.Collect(started->RequestId).State);

	const auto waiting = Pairing.WaitingRequests();
	BOOST_REQUIRE_EQUAL(waiting.size(), 1);
	BOOST_CHECK_EQUAL(waiting.front().Code, started->Code);
	BOOST_CHECK_EQUAL(waiting.front().PeerIp, "192.168.1.20");
	BOOST_CHECK(10min == waiting.front().ExpiresIn);

	BOOST_CHECK(Pairing.Approve(started->Code, MakeApproval()));
	BOOST_CHECK(Pairing.WaitingRequests().empty());
	BOOST_CHECK(!Pairing.Approve(started->Code, MakeApproval()));

	const auto claim = Pairing.Collect(started->RequestId);
	BOOST_CHECK(ClaimState::Approved == claim.State);
	BOOST_CHECK_EQUAL(claim.Approved.Label, "Gym panel");
	BOOST_CHECK_EQUAL(claim.Approved.ApprovedBy, "admin-1");
	BOOST_CHECK(claim.Approved.Entitlements.Permits("equipment.view"));

	BOOST_CHECK(ClaimState::Unknown == Pairing.Collect(started->RequestId).State);
}

BOOST_FIXTURE_TEST_CASE(Test_PanelPairing_TheCodeDoesNotCollectTheApproval, PanelPairingFixture)
{
	const auto started = Pairing.Start("192.168.1.20");
	BOOST_REQUIRE(started.has_value());
	BOOST_REQUIRE(Pairing.Approve(started->Code, MakeApproval()));

	BOOST_CHECK(ClaimState::Unknown == Pairing.Collect(started->Code).State);
	BOOST_CHECK(ClaimState::Unknown == Pairing.Collect("").State);
	BOOST_CHECK(ClaimState::Approved == Pairing.Collect(started->RequestId).State);
}

BOOST_FIXTURE_TEST_CASE(Test_PanelPairing_RefusedRequestIsGone, PanelPairingFixture)
{
	const auto started = Pairing.Start("192.168.1.20");
	BOOST_REQUIRE(started.has_value());

	BOOST_CHECK(Pairing.Refuse(started->Code));
	BOOST_CHECK(!Pairing.Refuse(started->Code));
	BOOST_CHECK(ClaimState::Unknown == Pairing.Collect(started->RequestId).State);
}

BOOST_FIXTURE_TEST_CASE(Test_PanelPairing_RequestsExpire, PanelPairingFixture)
{
	const auto waiting = Pairing.Start("192.168.1.20");
	const auto approved = Pairing.Start("192.168.1.21");
	BOOST_REQUIRE(waiting.has_value() && approved.has_value());
	BOOST_REQUIRE(Pairing.Approve(approved->Code, MakeApproval()));

	Now += 10min;

	BOOST_CHECK(!Pairing.Approve(waiting->Code, MakeApproval()));
	BOOST_CHECK(ClaimState::Unknown == Pairing.Collect(waiting->RequestId).State);
	BOOST_CHECK(ClaimState::Unknown == Pairing.Collect(approved->RequestId).State);
}

BOOST_FIXTURE_TEST_CASE(Test_PanelPairing_OneWaitingRequestForEachSourceAndALimit, PanelPairingFixture)
{
	const auto first = Pairing.Start("192.168.1.20");
	const auto second = Pairing.Start("192.168.1.20");
	BOOST_REQUIRE(first.has_value() && second.has_value());
	BOOST_CHECK(ClaimState::Unknown == Pairing.Collect(first->RequestId).State);
	BOOST_CHECK(ClaimState::Pending == Pairing.Collect(second->RequestId).State);

	BOOST_CHECK(Pairing.Start("192.168.1.21").has_value());
	BOOST_CHECK(!Pairing.Start("192.168.1.22").has_value());

	Now += 10min;
	BOOST_CHECK(Pairing.Start("192.168.1.22").has_value());
}

BOOST_AUTO_TEST_SUITE_END()
