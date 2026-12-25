#include <chrono>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "kernel/command_tracker.h"

using namespace AqualinkAutomate::Kernel;
using namespace std::chrono_literals;

namespace
{
	struct TrackerFixture
	{
		TrackerFixture()
		{
			connection = tracker.CommandFinishedSignal.connect([this](const TrackedCommand& command) { finished.push_back(command); });
		}

		CommandTracker::Request MakeRequest(const std::string& target = {})
		{
			return CommandTracker::Request{ .description = "test command", .target = target, .evidence = [this](auto) { return panel_shows_it; } };
		}

		CommandState StateOf(const std::string& id) const { return tracker.Find(id)->state; }

		CommandTracker tracker;
		std::vector<TrackedCommand> finished;
		boost::signals2::scoped_connection connection;
		bool panel_shows_it{ false };
		const CommandTracker::SteadyTimePoint t0{ std::chrono::steady_clock::now() };
	};
}

BOOST_FIXTURE_TEST_SUITE(CommandTracker_TestSuite, TrackerFixture)

BOOST_AUTO_TEST_CASE(Evidence_AppliesTheCommand_AndIsAnnouncedOnce)
{
	const auto id = tracker.Track(MakeRequest(), t0);
	BOOST_CHECK_EQUAL(tracker.LastCommandId(), id);

	tracker.NotifySent(id, t0);
	tracker.Poll(t0 + 1s);
	BOOST_CHECK(CommandState::Queued == StateOf(id));
	BOOST_CHECK(finished.empty());

	panel_shows_it = true;
	tracker.Poll(t0 + 2s);
	tracker.Poll(t0 + 3s);
	BOOST_CHECK(CommandState::Applied == StateOf(id));
	BOOST_REQUIRE_EQUAL(finished.size(), 1u);
	BOOST_CHECK_EQUAL(finished[0].id, id);
	BOOST_CHECK(finished[0].finished_at.has_value());

	// A final state stays final.
	tracker.NotifyAbandoned(id, "too late");
	tracker.Poll(t0 + 24h);
	BOOST_CHECK(CommandState::Applied == StateOf(id));
}

BOOST_AUTO_TEST_CASE(SentWithoutEvidence_IsUnconfirmedAtTheDeadline)
{
	const auto id = tracker.Track(MakeRequest(), t0);
	tracker.NotifySent(id, t0 + 100s);   // the deadline runs from here, not from the queue time

	tracker.Poll(t0 + 100s + CommandTracker::CONFIRM_TIMEOUT - 1s);
	BOOST_CHECK(CommandState::Queued == StateOf(id));

	tracker.Poll(t0 + 100s + CommandTracker::CONFIRM_TIMEOUT);
	BOOST_CHECK(CommandState::Unconfirmed == StateOf(id));
	BOOST_CHECK(!tracker.Find(id)->detail.empty());
}

BOOST_AUTO_TEST_CASE(ControllerThatReportsNothing_IsUnconfirmedAtTheBackstop)
{
	const auto id = tracker.Track(MakeRequest(), t0);
	tracker.Poll(t0 + CommandTracker::SEND_TIMEOUT - 1s);
	BOOST_CHECK(CommandState::Queued == StateOf(id));
	tracker.Poll(t0 + CommandTracker::SEND_TIMEOUT);
	BOOST_CHECK(CommandState::Unconfirmed == StateOf(id));
}

BOOST_AUTO_TEST_CASE(Abandoned_IsFailedWithTheReason)
{
	const auto id = tracker.Track(MakeRequest(), t0);
	tracker.NotifyAbandoned(id, "menu step missing");
	BOOST_CHECK(CommandState::Failed == StateOf(id));
	BOOST_CHECK_EQUAL(tracker.Find(id)->detail, "menu step missing");
}

BOOST_AUTO_TEST_CASE(ScreenEdit_IgnoresEvidenceSeenBeforeItWasSent)
{
	// While a value is being edited the screen already shows the new value.
	std::optional<std::chrono::system_clock::time_point> asked_since;
	auto request = MakeRequest();
	request.evidence_only_after_sent = true;
	request.evidence = [&asked_since](std::chrono::system_clock::time_point since) { asked_since = since; return false; };

	const auto id = tracker.Track(request, t0);
	tracker.Poll(t0 + 1s);
	BOOST_CHECK(!asked_since.has_value());

	tracker.NotifySent(id, t0 + 1s);
	tracker.Poll(t0 + 2s);
	BOOST_REQUIRE(asked_since.has_value());
	BOOST_CHECK(asked_since.value() == (tracker.Find(id)->sent_at.value() + CommandTracker::EDIT_SETTLE_TIME));
}

BOOST_AUTO_TEST_CASE(NoPossibleEvidence_EndsWhenSent)
{
	const auto unknowable = tracker.Track(CommandTracker::Request{ .description = "press a button" }, t0);
	tracker.NotifySent(unknowable, t0);
	BOOST_CHECK(CommandState::Unconfirmed == StateOf(unknowable));

	const auto verified = tracker.Track(CommandTracker::Request{ .description = "write a program", .sent_is_confirmation = true }, t0);
	tracker.NotifySent(verified, t0);
	BOOST_CHECK(CommandState::Applied == StateOf(verified));
}

BOOST_AUTO_TEST_CASE(NewerCommandForTheSameTarget_EndsTheOlderOne)
{
	const auto unsent = tracker.Track(MakeRequest("pump"), t0);
	const auto other = tracker.Track(MakeRequest("light"), t0);
	const auto sent = tracker.Track(MakeRequest("pump"), t0);
	BOOST_CHECK(CommandState::Failed == StateOf(unsent));

	tracker.NotifySent(sent, t0);
	const auto latest = tracker.Track(MakeRequest("pump"), t0);
	BOOST_CHECK(CommandState::Unconfirmed == StateOf(sent));
	BOOST_CHECK(CommandState::Queued == StateOf(latest));
	BOOST_CHECK(CommandState::Queued == StateOf(other));
}

BOOST_AUTO_TEST_CASE(SubscriberMayStartAnotherCommand)
{
	int follow_ups{ 0 };
	const boost::signals2::scoped_connection nested = tracker.CommandFinishedSignal.connect([&](const TrackedCommand&)
		{
			if (follow_ups < 100)
			{
				++follow_ups;
				tracker.Track(CommandTracker::Request{ .description = "follow-up" }, t0);
			}
		});

	panel_shows_it = true;
	tracker.Track(MakeRequest(), t0);
	tracker.Track(MakeRequest(), t0);
	tracker.Poll(t0);
	BOOST_CHECK_EQUAL(follow_ups, 2);
}

BOOST_AUTO_TEST_CASE(OldCommandsAreForgotten)
{
	const auto first = tracker.Track(MakeRequest(), t0);
	for (std::size_t i = 0; i < CommandTracker::MAX_COMMANDS; ++i)
	{
		tracker.Track(MakeRequest(), t0);
	}
	BOOST_CHECK(!tracker.Find(first).has_value());
	BOOST_CHECK(tracker.Find(tracker.LastCommandId()).has_value());
	BOOST_CHECK(!tracker.Find("").has_value());
}

BOOST_AUTO_TEST_SUITE_END()
