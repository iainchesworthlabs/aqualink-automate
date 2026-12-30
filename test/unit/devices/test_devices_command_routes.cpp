#include <memory>

#include <boost/test/unit_test.hpp>

#include "jandy/devices/command_routes.h"
#include "jandy/devices/iaq_device.h"
#include "jandy/devices/iaq_direct_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/keypad_device.h"
#include "jandy/devices/onetouch_device.h"
#include "jandy/devices/serial_adapter_device.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using Capabilities::ActuationPriority;

namespace
{
	struct RoutesFixture : public Test::HubLocatorInjector
	{
		static std::shared_ptr<JandyDeviceType> Id(uint8_t id) { return std::make_shared<JandyDeviceType>(JandyDeviceId(id)); }

		SerialAdapterDevice adapter{ Id(0x48), *this, true };
		OneTouchDevice onetouch{ Id(0x41), *this, true };
		IAQDevice touch{ Id(0x30), *this, true };
		IAQDirectDevice direct{ Id(0xA0), *this };

		static std::optional<RouteRank> Rank(CommandKind command, const Interfaces::IDevice& device, std::string_view revision = "REV T")
		{
			return RankOf(command, device, ActuationPriority::Lowest, revision);
		}
	};
}

BOOST_FIXTURE_TEST_SUITE(CommandRoutes_TestSuite, RoutesFixture)

BOOST_AUTO_TEST_CASE(TheFastestRouteIsFirst)
{
	using enum CommandKind;

	BOOST_CHECK(Rank(SwitchAuxillary, adapter) < Rank(SwitchAuxillary, touch));
	BOOST_CHECK(Rank(SwitchAuxillary, adapter) < Rank(SwitchAuxillary, direct));
	BOOST_CHECK(Rank(SwitchAuxillary, direct) < Rank(SwitchAuxillary, touch));
	BOOST_CHECK(Rank(SwitchHeater, adapter) < Rank(SwitchHeater, direct));
	BOOST_CHECK(Rank(SetCirculation, adapter) < Rank(SetCirculation, direct));
	BOOST_CHECK(Rank(SwitchAuxillary, touch) < Rank(SwitchAuxillary, onetouch));
	BOOST_CHECK(Rank(SetChlorinator, touch) < Rank(SetChlorinator, onetouch));
	BOOST_CHECK(Rank(SetTemperature, direct) < Rank(SetTemperature, adapter));
	BOOST_CHECK(Rank(SetTemperature, adapter) < Rank(SetTemperature, touch));
	BOOST_CHECK(Rank(SetLight, direct).has_value());
}

BOOST_AUTO_TEST_CASE(ARouteThatThePanelDoesNotSupport_IsLeftOut)
{
	using enum CommandKind;

	BOOST_CHECK(!Rank(SetChlorinator, touch, "REV P").has_value());
	BOOST_CHECK(Rank(SetChlorinator, onetouch, "REV P").has_value());

	// While the revision is not known, the usual routes stay.
	BOOST_CHECK(Rank(SetChlorinator, touch, "").has_value());
	BOOST_CHECK(Rank(SwitchAuxillary, adapter, "").has_value());

	// The app adds the direct panel only with the features that are on, also if the person turned
	// them on for a revision that is too old.
	BOOST_CHECK(Rank(SetTemperature, direct, "REV S").has_value());
	BOOST_CHECK(Rank(SwitchAuxillary, direct, "REV S").has_value());
}

BOOST_AUTO_TEST_CASE(ADeviceWithNoRoute_IsRankedByItsPriority)
{
	const KeypadDevice keypad(Id(0x08), *this, false);
	const auto rank = [&keypad](ActuationPriority priority) { return RankOf(CommandKind::SwitchAuxillary, keypad, priority, "REV T"); };

	BOOST_REQUIRE(rank(ActuationPriority::High).has_value());
	BOOST_CHECK(RouteSpeed::OneMessage == rank(ActuationPriority::High)->speed);
	BOOST_CHECK(RouteSpeed::LastResort == rank(ActuationPriority::Lowest)->speed);
}

BOOST_AUTO_TEST_SUITE_END()
