#include <tuple>

#include <boost/test/unit_test.hpp>

#include "jandy/auxillaries/jandy_auxillary_id.h"
#include "jandy/auxillaries/jandy_auxillary_traits_types.h"
#include "jandy/factories/jandy_auxillary_factory.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"

#include "support/unit_test_ostream_support.h"

using namespace AqualinkAutomate;

BOOST_AUTO_TEST_SUITE(JandyAuxillaryFactory_TestSuite)

BOOST_AUTO_TEST_CASE(Instance_Test) 
{
    Factory::JandyAuxillaryFactory& instance1 = Factory::JandyAuxillaryFactory::Instance();
    Factory::JandyAuxillaryFactory& instance2 = Factory::JandyAuxillaryFactory::Instance();
    BOOST_TEST(&instance1 == &instance2);
}

// Pumps, heaters and the like have no aux id, so their type and label give the id. External
// references (a paired Matter accessory, an API client) must survive a restart.
BOOST_AUTO_TEST_CASE(CreateDevice_NamedEquipmentHasDeterministicId)
{
    using Kernel::AuxillaryTraitsTypes::AuxillaryTypes;

    Factory::JandyAuxillaryFactory& factory = Factory::JandyAuxillaryFactory::Instance();
    const auto id_for = [&factory](const std::string& status_line)
    {
        const auto device = factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(status_line));
        BOOST_TEST_REQUIRE(device.has_value());
        return device.value()->Id();
    };

    BOOST_CHECK(id_for("Pool Heat    OFF") == id_for("Pool Heat    OFF"));
    BOOST_CHECK(id_for("Pool Heat    OFF") != id_for("Spa Heat     OFF"));
    BOOST_CHECK(id_for("Pool Heat    OFF") == Kernel::AuxillaryDevice(AuxillaryTypes::Heater, "Pool Heat").Id());

    // The type is part of the identity: the device graph also treats these as two devices.
    BOOST_CHECK(Kernel::AuxillaryDevice(AuxillaryTypes::Heater, "X").Id() != Kernel::AuxillaryDevice(AuxillaryTypes::Pump, "X").Id());
}

BOOST_AUTO_TEST_CASE(CreateDevice_AuxHasDeterministicIdAndHardwareLabel)
{
    Factory::JandyAuxillaryFactory& factory = Factory::JandyAuxillaryFactory::Instance();

    auto a = factory.SerialAdapterDevice_CreateDevice(Auxillaries::JandyAuxillaryIds::Aux_5);
    auto b = factory.SerialAdapterDevice_CreateDevice(Auxillaries::JandyAuxillaryIds::Aux_5);
    BOOST_TEST_REQUIRE(a.has_value());
    BOOST_TEST_REQUIRE(b.has_value());

    // Same aux id -> SAME deterministic id, so a cache-restored device and a live-discovered
    // device for the same aux reconcile to one identity.
    BOOST_CHECK(a.value()->Id() == b.value()->Id());
    BOOST_CHECK(a.value()->Id() == Auxillaries::AuxStableId(Auxillaries::JandyAuxillaryIds::Aux_5));

    // Different aux id -> different id.
    auto c = factory.SerialAdapterDevice_CreateDevice(Auxillaries::JandyAuxillaryIds::Aux_6);
    BOOST_TEST_REQUIRE(c.has_value());
    BOOST_CHECK(a.value()->Id() != c.value()->Id());

    // The immutable hardware label carries the canonical aux-id form.
    BOOST_TEST_REQUIRE(a.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::HardwareLabelTrait{}));
    BOOST_CHECK_EQUAL(std::string{ *(a.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::HardwareLabelTrait{})) }, "Aux5");
}

// Variant spellings that the old length-gate rejected must now create an aux device. Rows
// are exactly 16 chars wide (the OneTouch screen width the state converter requires).
BOOST_AUTO_TEST_CASE(OneTouchDevice_CreateDevice_AcceptsAuxIdVariants)
{
    Factory::JandyAuxillaryFactory& factory = Factory::JandyAuxillaryFactory::Instance();

    const std::vector<std::string> rows =
    {
        std::string{ "Aux 5" } + std::string(8, ' ') + "OFF",   // 5 + 8 + 3 = 16
        std::string{ "AuxB1" } + std::string(9, ' ') + "ON",    // 5 + 9 + 2 = 16
    };

    for (const auto& row : rows)
    {
        BOOST_TEST_REQUIRE(row.size() == 16u);
        Utility::AuxillaryStateStringConverter state{ row };
        auto dev = factory.OneTouchDevice_CreateDevice(state);
        BOOST_TEST_REQUIRE(dev.has_value());
        BOOST_TEST(dev.value()->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}));
    }
}

BOOST_AUTO_TEST_CASE(SerialAdapterDevice_CreateDevice_Test)
{
    Factory::JandyAuxillaryFactory& factory = Factory::JandyAuxillaryFactory::Instance();

    const std::vector<Auxillaries::JandyAuxillaryIds> valid_aux_ids =
    {
        Auxillaries::JandyAuxillaryIds::Aux_1,
        Auxillaries::JandyAuxillaryIds::Aux_B1,
        Auxillaries::JandyAuxillaryIds::ExtraAux
    };
    
    {
        auto test_ptr = factory.SerialAdapterDevice_CreateDevice(valid_aux_ids[0]);
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(Auxillaries::JandyAuxillaryId{})) == Auxillaries::JandyAuxillaryIds::Aux_1);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryStatusTrait{})) == Kernel::AuxillaryStatuses::Unknown);
    }

    {
        auto test_ptr = factory.SerialAdapterDevice_CreateDevice(valid_aux_ids[1]);
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(Auxillaries::JandyAuxillaryId{})) == Auxillaries::JandyAuxillaryIds::Aux_B1);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryStatusTrait{})) == Kernel::AuxillaryStatuses::Unknown);
    }

    {
        auto test_ptr = factory.SerialAdapterDevice_CreateDevice(valid_aux_ids[2]);
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(Auxillaries::JandyAuxillaryId{})) == Auxillaries::JandyAuxillaryIds::ExtraAux);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryStatusTrait{})) == Kernel::AuxillaryStatuses::Unknown);
    }

    const std::vector<std::tuple<Auxillaries::JandyAuxillaryIds, Auxillaries::JandyAuxillaryStatuses>> valid_aux_ids_with_status =
    {
        { Auxillaries::JandyAuxillaryIds::Aux_1, Auxillaries::JandyAuxillaryStatuses::Off },
        { Auxillaries::JandyAuxillaryIds::Aux_B1, Auxillaries::JandyAuxillaryStatuses::On },
        { Auxillaries::JandyAuxillaryIds::ExtraAux, Auxillaries::JandyAuxillaryStatuses::Unknown }
    };

    {
        auto test_ptr = factory.SerialAdapterDevice_CreateDevice(std::get<Auxillaries::JandyAuxillaryIds>(valid_aux_ids_with_status[0]), std::get<Auxillaries::JandyAuxillaryStatuses>(valid_aux_ids_with_status[0]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(Auxillaries::JandyAuxillaryId{})) == Auxillaries::JandyAuxillaryIds::Aux_1);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryStatusTrait{})) == Kernel::AuxillaryStatuses::Off);
    }

    {
        auto test_ptr = factory.SerialAdapterDevice_CreateDevice(std::get<Auxillaries::JandyAuxillaryIds>(valid_aux_ids_with_status[1]), std::get<Auxillaries::JandyAuxillaryStatuses>(valid_aux_ids_with_status[1]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(Auxillaries::JandyAuxillaryId{})) == Auxillaries::JandyAuxillaryIds::Aux_B1);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryStatusTrait{})) == Kernel::AuxillaryStatuses::On);
    }

    {
        auto test_ptr = factory.SerialAdapterDevice_CreateDevice(std::get<Auxillaries::JandyAuxillaryIds>(valid_aux_ids_with_status[2]), std::get<Auxillaries::JandyAuxillaryStatuses>(valid_aux_ids_with_status[2]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(Auxillaries::JandyAuxillaryId{})) == Auxillaries::JandyAuxillaryIds::ExtraAux);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryStatusTrait{})) == Kernel::AuxillaryStatuses::Unknown);
    }

}

BOOST_AUTO_TEST_CASE(OneTouchDevice_CreateDevice_Test) 
{
    Factory::JandyAuxillaryFactory& factory = Factory::JandyAuxillaryFactory::Instance();

    const std::vector<std::string> valid_aux_label_and_status =
    {
        "Aux1         OFF",
        "Aux B1        ON",
        "Extra Aux    OFF",
        "AquaPure      ON",
        "Cleaner      OFF",
        "Heat Pump    OFF",
        "Pool Pump     ON",
        "Spillover    OFF",
        "Spa Heat     ENA"
    };

    {
        auto test_ptr = factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(valid_aux_label_and_status[0]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(Auxillaries::JandyAuxillaryId{})) == Auxillaries::JandyAuxillaryIds::Aux_1);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryStatusTrait{})) == Kernel::AuxillaryStatuses::Off);

    }

    {
        auto test_ptr = factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(valid_aux_label_and_status[1]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(Auxillaries::JandyAuxillaryId{})) == Auxillaries::JandyAuxillaryIds::Aux_B1);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryStatusTrait{})) == Kernel::AuxillaryStatuses::On);
    }

    {
        auto test_ptr = factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(valid_aux_label_and_status[2]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(Auxillaries::JandyAuxillaryId{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(Auxillaries::JandyAuxillaryId{})) == Auxillaries::JandyAuxillaryIds::ExtraAux);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryStatusTrait{})) == Kernel::AuxillaryStatuses::Off);
    }
    
    {
        auto test_ptr = factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(valid_aux_label_and_status[3]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Chlorinator);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::ChlorinatorStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::ChlorinatorStatusTrait{})) == Kernel::ChlorinatorStatuses::On);
    }

    {
        auto test_ptr = factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(valid_aux_label_and_status[4]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Cleaner);
    }

    {
        auto test_ptr = factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(valid_aux_label_and_status[5]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Heater);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::HeaterStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::HeaterStatusTrait{})) == Kernel::HeaterStatuses::Off);
    }

    {
        auto test_ptr = factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(valid_aux_label_and_status[6]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Pump);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::PumpStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::PumpStatusTrait{})) == Kernel::PumpStatuses::Running);
    }

    {
        auto test_ptr = factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(valid_aux_label_and_status[7]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Spillover);
    }

    {
        auto test_ptr = factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(valid_aux_label_and_status[8]));
        BOOST_TEST_REQUIRE(test_ptr.has_value());
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::AuxillaryTypeTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::AuxillaryTypeTrait{})) == AuxillaryTraitsTypes::AuxillaryTypes::Heater);
        BOOST_TEST_REQUIRE(test_ptr.value()->AuxillaryTraits.Has(AuxillaryTraitsTypes::HeaterStatusTrait{}));
        BOOST_TEST(*(test_ptr.value()->AuxillaryTraits.Get(AuxillaryTraitsTypes::HeaterStatusTrait{})) == Kernel::HeaterStatuses::Enabled);
    }

    static const std::vector<std::string> invalid_aux_label_and_status =
    {
        "Auxillary     ON",
        "Aux E1       OFF",
        "Sprinkler     ON",
        "Extra Aux 2  OFF",
        "Aux11         ON"
    };

    for (const auto& bad_device_and_status : invalid_aux_label_and_status)
    {
        BOOST_TEST(!factory.OneTouchDevice_CreateDevice(Utility::AuxillaryStateStringConverter(bad_device_and_status)).has_value());
    }
}

BOOST_AUTO_TEST_SUITE_END()
