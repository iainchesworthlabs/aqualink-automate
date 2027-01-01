# The Tracy client, with the build options that the application needs. The port of vcpkg
# has no features for most of them. See docs/profiling.md.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO wolfpld/tracy
    REF "v${VERSION}"
    SHA512 ec1991aa6689219e10f6390dddd648f62fcd5b55a28ee398fa0723af2af1169a01fd71fcd2e34f9d74e073c0b7cccc932509ac801062a10e287d0a248f7d71fd
    HEAD_REF master
    PATCHES
        fix-debug-install-dirs.patch # from the port of vcpkg (microsoft/vcpkg#52343)
)

# MANUAL_LIFETIME: no thread, no open port and no data until the application starts the client.
# NO_CODE_TRANSFER: a connected profiler cannot read source files or machine code.
# NO_BROADCAST: the client does not announce itself on the network.
# NO_CRASH_HANDLER: the client does not replace the signal handlers of the application.
vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DTRACY_ENABLE=ON
        -DTRACY_ON_DEMAND=ON
        -DTRACY_MANUAL_LIFETIME=ON
        -DTRACY_NO_CODE_TRANSFER=ON
        -DTRACY_NO_BROADCAST=ON
        -DTRACY_NO_CRASH_HANDLER=ON
        -DTRACY_NO_FRAME_IMAGE=ON
        -DTRACY_NO_VSYNC_CAPTURE=ON
        -DLEGACY=ON
        -DCMAKE_FIND_PACKAGE_TARGETS_GLOBAL=ON
    MAYBE_UNUSED_VARIABLES
        LEGACY
)
vcpkg_cmake_install()
vcpkg_copy_pdbs()
vcpkg_cmake_config_fixup(PACKAGE_NAME Tracy CONFIG_PATH "lib/cmake/Tracy")

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
