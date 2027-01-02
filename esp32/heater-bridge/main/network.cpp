#include "network.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "mdns.h"

#include "ethernet.h"
#include "settings_store.h"

namespace HeaterBridge::Network
{

	namespace
	{
		constexpr const char* HOST_NAME{ "heater-bridge" };

		enum class Mode : uint8_t
		{
			Off,
			Setup,
			Joining,
			Joined,
		};

		std::atomic<Mode> mode{ Mode::Off };
		std::atomic<uint32_t> address{ 0 };
		std::atomic<uint32_t> wired_address{ 0 };

		void OnEvent(void*, esp_event_base_t base, int32_t id, void* data)
		{
			if ((WIFI_EVENT == base) && ((WIFI_EVENT_STA_START == id) || (WIFI_EVENT_STA_DISCONNECTED == id)))
			{
				if (Mode::Setup != mode)
				{
					address = 0;
					mode = Mode::Joining;
					esp_wifi_connect();
				}
			}
			else if ((IP_EVENT == base) && (IP_EVENT_STA_GOT_IP == id))
			{
				address = static_cast<const ip_event_got_ip_t*>(data)->ip_info.ip.addr;
				mode = Mode::Joined;
			}
			else if ((IP_EVENT == base) && (IP_EVENT_ETH_GOT_IP == id))
			{
				wired_address = static_cast<const ip_event_got_ip_t*>(data)->ip_info.ip.addr;
			}
			else if ((IP_EVENT == base) && (IP_EVENT_ETH_LOST_IP == id))
			{
				wired_address = 0;
			}
		}

		void OpenSetupNetwork()
		{
			std::array<uint8_t, 6> mac{};
			esp_read_mac(mac.data(), ESP_MAC_WIFI_SOFTAP);

			wifi_config_t config{};
			const int size = std::snprintf(reinterpret_cast<char*>(config.ap.ssid), sizeof(config.ap.ssid), "Heater-Bridge-%02X%02X", mac[4], mac[5]);
			config.ap.ssid_len = static_cast<uint8_t>(size);
			const auto password = SettingsStore::SetupPassword();
			std::memcpy(config.ap.password, password.data(), password.size());
			config.ap.authmode = WIFI_AUTH_WPA2_PSK;
			config.ap.max_connection = 4;
			config.ap.channel = 1;

			mode = Mode::Setup;
			address = ESP_IP4TOADDR(192, 168, 4, 1);
			ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
			ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
			ESP_ERROR_CHECK(esp_wifi_start());
		}

		void JoinNetwork(const SettingsStore::WifiLogin& login)
		{
			wifi_config_t config{};
			std::memcpy(config.sta.ssid, login.name.data(), std::min(sizeof(config.sta.ssid), std::strlen(login.name.data())));
			std::memcpy(config.sta.password, login.password.data(), std::min(sizeof(config.sta.password), std::strlen(login.password.data())));

			mode = Mode::Joining;
			address = 0;
			ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
			ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
			ESP_ERROR_CHECK(esp_wifi_start());
			ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
		}
	}

	void Start()
	{
		ESP_ERROR_CHECK(esp_netif_init());
		ESP_ERROR_CHECK(esp_event_loop_create_default());
		auto* const station = esp_netif_create_default_wifi_sta();
		ESP_ERROR_CHECK(esp_netif_set_hostname(station, HOST_NAME));
		esp_netif_create_default_wifi_ap();

		wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
		ESP_ERROR_CHECK(esp_wifi_init(&config));
		ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
		ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, OnEvent, nullptr));
		ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, OnEvent, nullptr));

		// The page is at http://heater-bridge.local too.
		ESP_ERROR_CHECK(mdns_init());
		ESP_ERROR_CHECK(mdns_hostname_set(HOST_NAME));
		ESP_ERROR_CHECK(mdns_instance_name_set("Heater bridge"));
		ESP_ERROR_CHECK(mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0));

		const bool has_ethernet = StartEthernet();
		SettingsStore::WifiLogin login;
		if (SettingsStore::LoadWifi(login))
		{
			JoinNetwork(login);
		}
		else if (!has_ethernet)
		{
			OpenSetupNetwork();
		}
	}

	StatusText Status()
	{
		StatusText status;
		switch (mode)
		{
		case Mode::Off: status.mode = "off"; break;
		case Mode::Setup: status.mode = "setup"; break;
		case Mode::Joining: status.mode = "joining"; break;
		case Mode::Joined: status.mode = "joined"; break;
		}
		esp_ip4_addr_t ip{};
		ip.addr = address;
		if (0 != wired_address)
		{
			status.mode = "wired";
			ip.addr = wired_address;
		}
		esp_ip4addr_ntoa(&ip, status.address.data(), static_cast<int>(status.address.size()));
		return status;
	}

	const char* Join(std::string_view text)
	{
		const auto tab = text.find('\t');
		SettingsStore::WifiLogin login;
		if ((std::string_view::npos == tab) || (0 == tab) || (tab >= login.name.size()))
		{
			return "the network name is not valid";
		}

		const auto password = text.substr(tab + 1);
		if (((0 < password.size()) && (8 > password.size())) || (password.size() >= login.password.size()))
		{
			return "the password must have 8 to 63 characters";
		}

		std::copy_n(text.begin(), tab, login.name.begin());
		std::copy(password.begin(), password.end(), login.password.begin());
		SettingsStore::SaveWifi(login);

		mode = Mode::Setup;	// No reconnect while the mode changes.
		esp_wifi_stop();
		JoinNetwork(login);
		return "ok";
	}

}
// namespace HeaterBridge::Network
