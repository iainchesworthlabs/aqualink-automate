#include "devices/serial_adapter/serial_adapter_lights.h"

namespace AqualinkAutomate::Devices::SerialAdapter
{

	std::optional<LightPicture> LightPicture::Decode(std::span<const std::uint8_t> data)
	{
		constexpr std::size_t LIGHTS_PER_BYTE{ 4 };
		constexpr std::uint8_t ON_BIT{ 0x01 };
		constexpr std::uint8_t FLASHING_BIT{ 0x02 };

		if (BYTES != data.size())
		{
			return std::nullopt;
		}

		LightPicture picture;
		for (std::size_t light = 0; light < LIGHTS; ++light)
		{
			const auto bits = data[light / LIGHTS_PER_BYTE] >> (2 * (light % LIGHTS_PER_BYTE));
			if (0 != (bits & FLASHING_BIT))
			{
				picture.m_Lights[light] = LightState::Flashing;
			}
			else
			{
				picture.m_Lights[light] = (0 != (bits & ON_BIT)) ? LightState::On : LightState::Off;
			}
		}

		return picture;
	}

	LightState LightPicture::At(std::uint8_t light) const
	{
		return m_Lights.at(static_cast<std::size_t>(light) - 1);
	}

	std::optional<std::uint8_t> LightForAuxillary(Auxillaries::JandyAuxillaryIds aux_id, std::uint8_t auxillary_count)
	{
		// Panels with twelve relays or more: the RS-12 has 11 auxillaries, and the RS-2/10 has 10.
		constexpr std::uint8_t LARGE_PANEL_AUXILLARIES{ 10 };

		using enum Auxillaries::JandyAuxillaryIds;

		switch (aux_id)
		{
		case Aux_1: return std::uint8_t{ 5 };
		case Aux_2: return std::uint8_t{ 4 };
		case Aux_3: return std::uint8_t{ 3 };
		default: break;
		}

		if (0 == auxillary_count)
		{
			return std::nullopt;
		}

		if (auxillary_count < LARGE_PANEL_AUXILLARIES)
		{
			switch (aux_id)
			{
			case Aux_4: return std::uint8_t{ 9 };
			case Aux_5: return std::uint8_t{ 8 };
			case Aux_6: return std::uint8_t{ 12 };
			case Aux_7: return std::uint8_t{ 1 };
			default: return std::nullopt;
			}
		}

		switch (aux_id)
		{
		case Aux_4: return std::uint8_t{ 2 };
		case Aux_5: return std::uint8_t{ 11 };
		case Aux_6: return std::uint8_t{ 10 };
		case Aux_7: return std::uint8_t{ 9 };
		case Aux_B1: return std::uint8_t{ 8 };
		case Aux_B2: return std::uint8_t{ 12 };
		case Aux_B3: return std::uint8_t{ 1 };
		case Aux_B4: return std::uint8_t{ 13 };
		default: return std::nullopt;
		}
	}

}
// namespace AqualinkAutomate::Devices::SerialAdapter
