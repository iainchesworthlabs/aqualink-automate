# ---------------------------------------------------------------------------
# stamp_web_asset_addresses.cmake
# ===============================
# Adds "?v=<hash>" to the address of each script and style sheet in a (copied or
# installed) index.html. The hash is that of the contents of all scripts and
# style sheets, so an update of the application gives them new addresses.
#
# The server sends "Cache-Control: no-cache", but some reverse proxies replace
# this and tell the browser to keep scripts and style sheets for hours. After an
# update, the new page then operated with the old scripts. index.html itself is
# not affected, because its address has no file extension.
#
# Invoked via:  cmake -D WEB_DIR=<folder with index.html> -P <this>
# A folder without index.html is a quiet no-op.
# ---------------------------------------------------------------------------

if(NOT EXISTS "${WEB_DIR}/index.html")
    return()
endif()

# sw.js has the build version in it, and no page loads it as a script.
file(GLOB_RECURSE _assets RELATIVE "${WEB_DIR}" "${WEB_DIR}/*.js" "${WEB_DIR}/*.css")
list(REMOVE_ITEM _assets "sw.js")
list(SORT _assets)

set(_hashes "")
foreach(_asset IN LISTS _assets)
    file(SHA256 "${WEB_DIR}/${_asset}" _hash)
    string(APPEND _hashes "${_asset} ${_hash}\n")
endforeach()
string(SHA256 _version "${_hashes}")
string(SUBSTRING "${_version}" 0 12 _version)

file(READ "${WEB_DIR}/index.html" _page)
string(REGEX REPLACE
    "(src|href)=\"([^\":?]+\\.(js|css))(\\?v=[0-9a-f]*)?\""
    "\\1=\"\\2?v=${_version}\""
    _page "${_page}")
file(WRITE "${WEB_DIR}/index.html" "${_page}")
