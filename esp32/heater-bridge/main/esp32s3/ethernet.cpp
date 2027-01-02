#include "ethernet.h"

#include <array>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_eth.h"
#include "esp_mac.h"
#include "esp_netif.h"

#include "pins.h"

namespace HeaterBridge
{

	// A W5500 on SPI. Without the chip the driver finds a wrong version number and stops, and the board
	// uses Wi-Fi only.
	bool StartEthernet()
	{
		spi_bus_config_t bus{};
		bus.mosi_io_num = Pins::ETHERNET_OUTPUT;
		bus.miso_io_num = Pins::ETHERNET_INPUT;
		bus.sclk_io_num = Pins::ETHERNET_CLOCK;
		bus.quadwp_io_num = -1;
		bus.quadhd_io_num = -1;
		if (ESP_OK != spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO))
		{
			return false;
		}
		gpio_install_isr_service(0);

		spi_device_interface_config_t device{};
		device.mode = 0;
		device.clock_speed_hz = 20'000'000;
		device.queue_size = 20;
		device.spics_io_num = Pins::ETHERNET_SELECT;

		eth_w5500_config_t chip = ETH_W5500_DEFAULT_CONFIG(SPI2_HOST, &device);
		chip.int_gpio_num = Pins::ETHERNET_INTERRUPT;
		const eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
		eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
		phy_config.reset_gpio_num = Pins::ETHERNET_RESET;

		auto* const mac = esp_eth_mac_new_w5500(&chip, &mac_config);
		auto* const phy = esp_eth_phy_new_w5500(&phy_config);
		esp_eth_handle_t driver{ nullptr };
		const esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
		if ((nullptr == mac) || (nullptr == phy) || (ESP_OK != esp_eth_driver_install(&config, &driver)))
		{
			if (nullptr != mac)
			{
				mac->del(mac);
			}
			if (nullptr != phy)
			{
				phy->del(phy);
			}
			spi_bus_free(SPI2_HOST);
			return false;
		}

		std::array<uint8_t, 6> address{};
		ESP_ERROR_CHECK(esp_read_mac(address.data(), ESP_MAC_ETH));
		ESP_ERROR_CHECK(esp_eth_ioctl(driver, ETH_CMD_S_MAC_ADDR, address.data()));

		const esp_netif_config_t netif_config = ESP_NETIF_DEFAULT_ETH();
		auto* const netif = esp_netif_new(&netif_config);
		ESP_ERROR_CHECK(esp_netif_set_hostname(netif, "heater-bridge"));
		ESP_ERROR_CHECK(esp_netif_attach(netif, esp_eth_new_netif_glue(driver)));
		ESP_ERROR_CHECK(esp_eth_start(driver));
		return true;
	}

}
// namespace HeaterBridge
