#include <boost/test/unit_test.hpp>

#include <nlohmann/json.hpp>

#include "interfaces/icommanddispatcher.h"
#include "scheduling/run_result.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Scheduling;

BOOST_AUTO_TEST_SUITE(TestSuite_RunResult)

BOOST_AUTO_TEST_CASE(Status_RoundTripsThroughItsWireName)
{
	for (const auto status : { RunStatus::Accepted, RunStatus::Retrying, RunStatus::Busy, RunStatus::Suppressed, RunStatus::Superseded, RunStatus::Failed })
	{
		const auto parsed = RunStatusFromString(RunStatusToString(status));
		BOOST_REQUIRE(parsed.has_value());
		BOOST_CHECK(status == *parsed);
	}

	BOOST_CHECK(!RunStatusFromString("finished").has_value());
}

BOOST_AUTO_TEST_CASE(Json_RoundTrips_AndOmitsAnEmptyReason)
{
	const RunResult accepted{ .status = RunStatus::Accepted, .at = 1'766'000'000, .reason = {} };
	BOOST_CHECK(!ToJson(accepted).contains("reason"));
	BOOST_CHECK(accepted == RunResultFromJson(ToJson(accepted)));

	const RunResult failed{ .status = RunStatus::Failed, .at = 5, .reason = "device_not_found" };
	BOOST_CHECK(failed == RunResultFromJson(ToJson(failed)));
}

BOOST_AUTO_TEST_CASE(Json_MalformedReadsAsNoResult)
{
	for (const auto* text : { "null", "[]", "{}", R"({"status":"accepted"})", R"({"status":7,"at":1})", R"({"status":"nope","at":1})", R"({"status":"accepted","at":"now"})" })
	{
		BOOST_TEST_CONTEXT(text)
		{
			BOOST_CHECK(!RunResultFromJson(nlohmann::json::parse(text)).has_value());
		}
	}
}

BOOST_AUTO_TEST_CASE(CommandResult_MapsToStableReasons)
{
	using enum Interfaces::ICommandDispatcher::CommandResult;

	BOOST_CHECK_EQUAL(CommandResultToReason(DeviceNotFound), "device_not_found");
	BOOST_CHECK_EQUAL(CommandResultToReason(NoSerialAdapter), "no_controller");
	BOOST_CHECK_EQUAL(CommandResultToReason(UnknownEquipmentType), "unknown_equipment_type");
	BOOST_CHECK_EQUAL(CommandResultToReason(InvalidValue), "invalid_value");
	BOOST_CHECK_EQUAL(CommandResultToReason(Busy), "busy");
	BOOST_CHECK(CommandResultToReason(Success).empty());
}

BOOST_AUTO_TEST_SUITE_END()
