file(GLOB CORE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../core/*.cpp)

# HEATER_BRIDGE_QEMU=1 makes a firmware for the chip emulator, which has no radio.
# Otherwise the folder with the name of the chip has its pins and its wired network.
set(BOARD_FOLDER ${IDF_TARGET})
set(NETWORK_SOURCES network.cpp ${IDF_TARGET}/ethernet.cpp)
if(HEATER_BRIDGE_QEMU)
    set(BOARD_FOLDER qemu)
    set(NETWORK_SOURCES qemu/network.cpp)
endif()

idf_component_register(
    SRCS
        main.cpp
        bench_uart.cpp
        bus_uart.cpp
        control_task.cpp
        guard_task.cpp
        management.cpp
        settings_store.cpp
        shared_state.cpp
        trace.cpp
        usb_link.cpp
        web_server.cpp
        ${NETWORK_SOURCES}
        ${CORE_SOURCES}
    INCLUDE_DIRS . ${BOARD_FOLDER} ../core
    EMBED_TXTFILES ../web/index.html
    EMBED_FILES ../../../assets/web/vendor/fonts/hanken-3.woff2
    PRIV_REQUIRES
        app_update bootloader_support esp_app_format esp_driver_gpio esp_driver_spi esp_driver_uart
        esp_driver_usb_serial_jtag esp_eth esp_http_server esp_psram esp_netif esp_timer esp_wifi hal nvs_flash
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)
