#------------------------------------------------------------------------------
# Emscripten (WebAssembly) Toolchain Configuration
#------------------------------------------------------------------------------
#
# Used only for the browser demo (docs/browser-demo.md).

message(STATUS "Configuring Emscripten Toolchain (WebAssembly)")

if(NOT DEFINED ENV{EMSDK})
    message(FATAL_ERROR "The environment variable EMSDK is not set. Activate the emsdk first (source <emsdk>/emsdk_env.sh).")
endif()

# Must agree with cmake/vcpkg/triplets/wasm32-emscripten.cmake: all objects in one
# WebAssembly module use the same exception model.
set(CMAKE_C_FLAGS_INIT "-fwasm-exceptions -sSUPPORT_LONGJMP=wasm")
set(CMAKE_CXX_FLAGS_INIT "-fwasm-exceptions -sSUPPORT_LONGJMP=wasm")

# People download this module, so size is more important than speed.
set(CMAKE_C_FLAGS_RELEASE "-Os -DNDEBUG" CACHE STRING "")
set(CMAKE_CXX_FLAGS_RELEASE "-Os -DNDEBUG" CACHE STRING "")

include("$ENV{EMSDK}/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake")

# vcpkg packages are not below the Emscripten sysroot.
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
