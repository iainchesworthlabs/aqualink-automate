#pragma once

#include <array>
#include <string_view>

#include "bridge_app.h"

namespace HeaterBridge::SettingsStore
{

	struct WifiLogin
	{
		std::array<char, 33> name{};
		std::array<char, 65> password{};
	};

	// Call it before the network starts.
	void Start();

	StoredSettings Load();
	void Save(const StoredSettings& settings);

	bool LoadWifi(WifiLogin& login);
	void SaveWifi(const WifiLogin& login);

	// Secrets that the board makes at its first start, and that belong on its label.
	std::array<char, 13> SetupPassword();
	std::array<char, 7> Pin();

	// The PIN must have 6 digits.
	bool ChangePin(std::string_view pin);

	// Forgets everything except the setup password and the first PIN, which are on the label.
	void Clear();

}
// namespace HeaterBridge::SettingsStore
