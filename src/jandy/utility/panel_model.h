#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "kernel/equipment_versions.h"

namespace AqualinkAutomate::Utility
{

	// The name of a panel ("RS-8 Combo") for the model number that the RS Serial Adapter reports.
	// The names are the same as on the panel, and as the keys of PoolConfigurationDecoder.
	//
	// The numbers come from the AqualinkD project. No recording confirms them yet.
	std::optional<std::string_view> PanelTypeFromModelNumber(uint16_t model_number);

	// True for the name of a panel ("RS-8 Combo", "PD-8 Only", "RS-2/6 Dual"), also for a size that the
	// app does not know. False for other text with a hyphen, such as the menu row "Cover-Pools".
	bool IsPanelType(std::string_view text);

	// Stores a row of the iAqualink "Help" page ("Model:\tRS-8 Combo", "AquaLink:\tREV T",
	// "CPU p/n:\tB0029221") as the type, revision and model of the panel. It keeps a revision that
	// is more exact: the OneTouch shows "REV T.0.1" where this page has only "REV T". Other rows,
	// and rows without a correct value, have no effect. Returns true when the row was one of these three.
	bool NotePanelDetail(Kernel::EquipmentVersions& versions, const std::string& row);

}
// namespace AqualinkAutomate::Utility
