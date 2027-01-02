#include "settings_store.h"

#include <algorithm>
#include <string_view>

#include "bootloader_random.h"
#include "esp_check.h"
#include "esp_random.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace HeaterBridge::SettingsStore
{

	namespace
	{
		constexpr const char* SPACE{ "heater" };
		nvs_handle_t storage{ 0 };

		template<typename VALUE>
		bool Read(const char* key, VALUE& value)
		{
			VALUE stored{};
			std::size_t size = sizeof(stored);
			if ((ESP_OK != nvs_get_blob(storage, key, &stored, &size)) || (sizeof(stored) != size))
			{
				return false;
			}
			value = stored;
			return true;
		}

		template<typename VALUE>
		void Write(const char* key, const VALUE& value)
		{
			ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_blob(storage, key, &value, sizeof(value)));
			ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_commit(storage));
		}

		template<std::size_t SIZE>
		std::array<char, SIZE> SecretFor(const char* key, std::string_view letters)
		{
			std::array<char, SIZE> secret{};
			if (!Read(key, secret))
			{
				// The chip has no good random numbers before its radio runs, except with this extra source.
				bootloader_random_enable();
				for (std::size_t i = 0; i < (SIZE - 1); ++i)
				{
					secret[i] = letters[esp_random() % letters.size()];
				}
				bootloader_random_disable();
				Write(key, secret);
			}
			return secret;
		}
	}

	void Start()
	{
		const auto result = nvs_flash_init();
		if ((ESP_ERR_NVS_NO_FREE_PAGES == result) || (ESP_ERR_NVS_NEW_VERSION_FOUND == result))
		{
			ESP_ERROR_CHECK(nvs_flash_erase());
			ESP_ERROR_CHECK(nvs_flash_init());
		}
		ESP_ERROR_CHECK(nvs_open(SPACE, NVS_READWRITE, &storage));

		// Make the secrets now, before the radio needs the source of random numbers.
		SetupPassword();
		Pin();
	}

	StoredSettings Load()
	{
		StoredSettings settings;
		Read("settings", settings);
		return settings;
	}

	void Save(const StoredSettings& settings)
	{
		Write("settings", settings);
	}

	bool LoadWifi(WifiLogin& login)
	{
		return Read("wifi", login) && ('\0' != login.name[0]);
	}

	void SaveWifi(const WifiLogin& login)
	{
		Write("wifi", login);
	}

	std::array<char, 13> SetupPassword()
	{
		// No letters or digits that look alike on a label.
		return SecretFor<13>("setup", "abcdefghjkmnpqrstuvwxyz23456789");
	}

	std::array<char, 7> Pin()
	{
		std::array<char, 7> changed{};
		return Read("own_pin", changed) ? changed : SecretFor<7>("pin", "0123456789");
	}

	bool ChangePin(std::string_view pin)
	{
		std::array<char, 7> changed{};
		if (((changed.size() - 1) != pin.size()) || !std::all_of(pin.begin(), pin.end(), [](char letter) { return ('0' <= letter) && ('9' >= letter); }))
		{
			return false;
		}
		std::copy(pin.begin(), pin.end(), changed.begin());
		Write("own_pin", changed);
		return true;
	}

	void Clear()
	{
		for (const char* const key : { "settings", "wifi", "own_pin" })
		{
			nvs_erase_key(storage, key);
		}
		ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_commit(storage));
	}

}
// namespace HeaterBridge::SettingsStore
