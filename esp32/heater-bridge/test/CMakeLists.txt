cmake_minimum_required(VERSION 3.22)
project(heater_bridge_tests CXX)

# The rules, the protocol and the mock heaters, built and tested on a PC without a board.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

file(GLOB CORE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../core/*.cpp)
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/../version.txt VERSION LIMIT_COUNT 1)
list(APPEND CORE_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../emulator/virtual_board.cpp)
add_compile_definitions(HEATER_BRIDGE_VERSION="${VERSION}")
include_directories(../core ../emulator)

add_executable(heater_bridge_tests test_main.cpp ${CORE_SOURCES})
target_compile_options(heater_bridge_tests PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(heater_bridge_tests PRIVATE -fsanitize=address,undefined)

# The same firmware logic as a program on the PC. It speaks the packet format of the USB cable on its
# standard input and output, so tools/bench.py and the web page work without a board.
add_executable(heater_bridge_simulator simulator.cpp ${CORE_SOURCES})
target_compile_options(heater_bridge_simulator PRIVATE -Wall -Wextra -Werror)

enable_testing()
add_test(NAME heater_bridge_tests COMMAND heater_bridge_tests)
