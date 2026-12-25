# WebAssembly, for the browser demo (docs/browser-demo.md). Needs an activated
# emsdk: the environment variable EMSDK gives its folder.
set(VCPKG_ENV_PASSTHROUGH_UNTRACKED EMSDK PATH)

set(VCPKG_TARGET_ARCHITECTURE wasm32)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Emscripten)
set(VCPKG_BUILD_TYPE release)

# One exception model for the application and its dependencies. Emscripten drops the
# catch blocks of code that is compiled without one.
set(VCPKG_C_FLAGS "-fwasm-exceptions -sSUPPORT_LONGJMP=wasm")
set(VCPKG_CXX_FLAGS "-fwasm-exceptions -sSUPPORT_LONGJMP=wasm")

set(EMSCRIPTEN_ROOT "$ENV{EMSDK}/upstream/emscripten")
set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "${VCPKG_ROOT_DIR}/scripts/toolchains/emscripten.cmake")
