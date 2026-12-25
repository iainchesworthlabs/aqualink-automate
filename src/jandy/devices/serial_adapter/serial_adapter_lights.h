#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "auxillaries/jandy_auxillary_id.h"

namespace AqualinkAutomate::Devices::SerialAdapter
{

	// The equipment lights in each Serial Adapter poll (command 0x02). The poll has five data bytes
	// with twenty lights of two bits each, the same as the lights on the panel of an RS keypad. So
	// the adapter gets the state of the equipment in each poll, and does not have to ask for it.
	enum class LightState : std::uint8_t
	{
		Off,
		On,
		Flashing    // the panel changes something, so this is not a final state
	};

	class LightPicture
	{
	public:
		static constexpr std::size_t BYTES{ 5 };
		static constexpr std::size_t LIGHTS{ 20 };

		// The position of each light, counted from 1. These are the same on all panel sizes.
		static constexpr std::uint8_t SPA{ 6 };
		static constexpr std::uint8_t FILTER_PUMP{ 7 };
		static constexpr std::uint8_t POOL_HEATER_HEATING{ 15 };
		static constexpr std::uint8_t POOL_HEATER_ENABLED{ 16 };
		static constexpr std::uint8_t SPA_HEATER_HEATING{ 17 };
		static constexpr std::uint8_t SPA_HEATER_ENABLED{ 18 };
		static constexpr std::uint8_t SOLAR_HEATING{ 19 };
		static constexpr std::uint8_t SOLAR_ENABLED{ 20 };

		// Returns nullopt if the data does not have the correct length.
		static std::optional<LightPicture> Decode(std::span<const std::uint8_t> data);

		LightState At(std::uint8_t light) const;

		bool operator==(const LightPicture&) const = default;

	private:
		std::array<LightState, LIGHTS> m_Lights{};
	};

	// The light that shows this relay, on a panel with this number of auxillary relays (0 = not
	// known). Large panels use other positions, and have no lights for the last relays. Returns
	// nullopt if there is no light, or if its position depends on a panel size that is not known.
	std::optional<std::uint8_t> LightForAuxillary(Auxillaries::JandyAuxillaryIds aux_id, std::uint8_t auxillary_count);

}
// namespace AqualinkAutomate::Devices::SerialAdapter
