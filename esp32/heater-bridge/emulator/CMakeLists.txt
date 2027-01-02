cmake_minimum_required(VERSION 3.22)
project(heater_bridge_emulator CXX)

# The firmware as a program for a PC, with its web page and a serial port.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)
file(GLOB CORE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../core/*.cpp)
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/../version.txt VERSION LIMIT_COUNT 1)

# The page and its font become part of the program.
set(PAGE_FILE ${CMAKE_CURRENT_SOURCE_DIR}/../web/index.html)
set(FONT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/../../../assets/web/vendor/fonts/hanken-3.woff2)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PAGE_FILE} ${FONT_FILE})
set(CONTENT "")
foreach(ITEM PAGE FONT)
    file(READ ${${ITEM}_FILE} HEX_TEXT HEX)
    string(REGEX REPLACE "(..)" "0x\\1," BYTES "${HEX_TEXT}")
    string(APPEND CONTENT "extern const unsigned char ${ITEM}[];\nextern const unsigned long ${ITEM}_SIZE;\nconst unsigned char ${ITEM}[] = {${BYTES}};\nconst unsigned long ${ITEM}_SIZE = sizeof(${ITEM});\n")
endforeach()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/content.cpp CONTENT "${CONTENT}" @ONLY)

if(WIN32)
    set(PLATFORM_SOURCES windows/serial_port.cpp windows/tcp.cpp)
    set(PLATFORM_LIBRARIES ws2_32)
else()
    set(PLATFORM_SOURCES posix/serial_port.cpp posix/tcp.cpp)
endif()

add_executable(heater-bridge-emulator
    main.cpp virtual_board.cpp web_server.cpp ${PLATFORM_SOURCES}
    ${CORE_SOURCES} ${CMAKE_CURRENT_BINARY_DIR}/content.cpp
)
target_include_directories(heater-bridge-emulator PRIVATE . ../core)
target_compile_definitions(heater-bridge-emulator PRIVATE HEATER_BRIDGE_VERSION="${VERSION}")
target_compile_options(heater-bridge-emulator PRIVATE -Wall -Wextra -Werror)
target_link_options(heater-bridge-emulator PRIVATE -static)
target_link_libraries(heater-bridge-emulator PRIVATE Threads::Threads ${PLATFORM_LIBRARIES})
