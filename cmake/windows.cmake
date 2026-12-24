# Builds Tree MD for Windows on Linux, with MinGW-w64; used by tools/package_windows.sh, which also makes the libraries.
include("${CMAKE_CURRENT_LIST_DIR}/../../cna/cmake/toolchains/mingw-w64.cmake")
set(TREEMD_WINDOWS_LIBRARIES "$ENV{HOME}/deps/tree-md-mingw")
set(TREEMD_WINDOWS_CURL "$ENV{HOME}/deps/curl-mingw-8.22.0/curl-8.22.0_3-win64-mingw")
list(APPEND CMAKE_FIND_ROOT_PATH "${TREEMD_WINDOWS_LIBRARIES}" "${TREEMD_WINDOWS_CURL}")
