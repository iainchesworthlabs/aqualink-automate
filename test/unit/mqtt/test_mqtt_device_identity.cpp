#include <boost/test/unit_test.hpp>

#include <memory>
#include <string>
#include <vector>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "mqtt/mqtt_device_identity.h"

using namespace AqualinkAutomate;

namespace
{
	std::shared_ptr<Kernel::AuxillaryDevice> MakeCircuit(const std::string& label, const std::string& hardware_label = {})
	{
		auto device = std::make_shared<Kernel::AuxillaryDevice>(label);
		if (!hardware_label.empty())
		{
			device->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::HardwareLabelTrait{}, hardware_label);
		}
		return device;
	}

	void CheckIdentity(const Mqtt::DeviceIdentity& identity, const std::string& slug, const std::string& name)
	{
		BOOST_CHECK_EQUAL(identity.slug, slug);
		BOOST_CHECK_EQUAL(identity.name, name);
	}
}

BOOST_AUTO_TEST_SUITE(TestSuite_MqttDeviceIdentity)

BOOST_AUTO_TEST_CASE(Test_DifferentLabels_KeepThePlainKey)
{
	const auto identities = Mqtt::IdentifyDevices({ MakeCircuit("Pool Light", "Aux1"), MakeCircuit("Spa Jets", "Aux B1") });

	BOOST_REQUIRE_EQUAL(identities.size(), 2u);
	CheckIdentity(identities[0], "pool_light", "Pool Light");
	CheckIdentity(identities[1], "spa_jets", "Spa Jets");
}

BOOST_AUTO_TEST_CASE(Test_SameLabel_LowestCircuitKeepsThePlainKey_InAnyOrder)
{
	const auto aux2 = MakeCircuit("Swim Jet", "Aux2");
	const auto aux3 = MakeCircuit("Swim Jet", "Aux3");
	const auto aux_b1 = MakeCircuit("Swim Jet", "Aux B1");

	for (const auto& devices : { std::vector{ aux2, aux3, aux_b1 }, std::vector{ aux_b1, aux3, aux2 } })
	{
		for (const auto& identity : Mqtt::IdentifyDevices(devices))
		{
			if (identity.device == aux2) { CheckIdentity(identity, "swim_jet", "Swim Jet"); }
			if (identity.device == aux3) { CheckIdentity(identity, "swim_jet_aux3", "Swim Jet (Aux3)"); }
			if (identity.device == aux_b1) { CheckIdentity(identity, "swim_jet_aux_b1", "Swim Jet (Aux B1)"); }
		}
	}
}

BOOST_AUTO_TEST_CASE(Test_LabelsWithTheSameKey_AreToldApart)
{
	const auto identities = Mqtt::IdentifyDevices({ MakeCircuit("Pool Light", "Aux1"), MakeCircuit("POOL-LIGHT", "Aux4") });

	BOOST_REQUIRE_EQUAL(identities.size(), 2u);
	CheckIdentity(identities[0], "pool_light", "Pool Light");
	CheckIdentity(identities[1], "pool_light_aux4", "POOL-LIGHT (Aux4)");
}

BOOST_AUTO_TEST_CASE(Test_NoHardwareLabel_SharesTheKey)
{
	const auto identities = Mqtt::IdentifyDevices({ MakeCircuit("Pool Light"), MakeCircuit("Pool Light") });

	BOOST_REQUIRE_EQUAL(identities.size(), 2u);
	CheckIdentity(identities[0], "pool_light", "Pool Light");
	CheckIdentity(identities[1], "pool_light", "Pool Light");
}

BOOST_AUTO_TEST_CASE(Test_NullAndUnlabelledDevices_AreLeftOut)
{
	const auto identities = Mqtt::IdentifyDevices({ nullptr, std::make_shared<Kernel::AuxillaryDevice>(), MakeCircuit("Pool Light") });

	BOOST_REQUIRE_EQUAL(identities.size(), 1u);
	CheckIdentity(identities[0], "pool_light", "Pool Light");
}

BOOST_AUTO_TEST_SUITE_END()
