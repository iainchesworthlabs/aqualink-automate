#include "network.h"

#include <atomic>

#include "esp_check.h"
#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_event.h"
#include "esp_netif.h"

// The network of Espressif's QEMU, which has no radio. Only the build for that emulator uses this file.
namespace HeaterBridge::Network
{

	namespace
	{
		std::atomic<uint32_t> address{ 0 };

		void OnAddress(void*, esp_event_base_t, int32_t, void* data)
		{
			address = static_cast<const ip_event_got_ip_t*>(data)->ip_info.ip.addr;
		}
	}

	void Start()
	{
		ESP_ERROR_CHECK(esp_netif_init());
		ESP_ERROR_CHECK(esp_event_loop_create_default());
		ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, OnAddress, nullptr));

		const eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
		eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
		phy_config.autonego_timeout_ms = 100;
		const esp_eth_config_t config = ETH_DEFAULT_CONFIG(esp_eth_mac_new_openeth(&mac_config), esp_eth_phy_new_dp83848(&phy_config));
		esp_eth_handle_t driver{ nullptr };
		ESP_ERROR_CHECK(esp_eth_driver_install(&config, &driver));

		const esp_netif_config_t netif_config = ESP_NETIF_DEFAULT_ETH();
		auto* const netif = esp_netif_new(&netif_config);
		ESP_ERROR_CHECK(esp_netif_attach(netif, esp_eth_new_netif_glue(driver)));
		ESP_ERROR_CHECK(esp_eth_start(driver));
	}

	StatusText Status()
	{
		StatusText status;
		status.mode = "wired";
		esp_ip4_addr_t ip{};
		ip.addr = address;
		esp_ip4addr_ntoa(&ip, status.address.data(), static_cast<int>(status.address.size()));
		return status;
	}

	const char* Join(std::string_view)
	{
		return "the emulator has no Wi-Fi";
	}

}
// namespace HeaterBridge::Network
