file(GLOB CORE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../core/*.cpp)

idf_component_register(
    SRCS
        main.cpp
        bench_uart.cpp
        bus_uart.cpp
        network.cpp
        settings_store.cpp
        shared_state.cpp
        trace.cpp
        usb_link.cpp
        web_server.cpp
        ${CORE_SOURCES}
    INCLUDE_DIRS . ../core
    EMBED_TXTFILES ../web/index.html
    PRIV_REQUIRES
        esp_driver_gpio esp_driver_uart esp_driver_usb_serial_jtag esp_http_server
        esp_netif esp_timer esp_wifi hal nvs_flash
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)
