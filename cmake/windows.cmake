# Builds Tree MD for Windows on Linux, with MinGW-w64; used by tools/package_windows.sh, which also makes the libraries.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

# The one with the threads of POSIX, as that of Qt; it has another name where both are installed.
set(compiler x86_64-w64-mingw32)
find_program(TREEMD_POSIX_COMPILER ${compiler}-g++-posix)
if(TREEMD_POSIX_COMPILER)
    set(threads -posix)
endif()
set(CMAKE_C_COMPILER ${compiler}-gcc${threads})
set(CMAKE_CXX_COMPILER ${compiler}-g++${threads})
set(CMAKE_RC_COMPILER ${compiler}-windres)

set(TREEMD_WINDOWS_LIBRARIES "$ENV{HOME}/deps/tree-md-mingw")
set(TREEMD_WINDOWS_CURL "$ENV{HOME}/deps/curl-mingw-8.22.0/curl-8.22.0_3-win64-mingw")
set(TREEMD_WINDOWS_QT "$ENV{HOME}/deps/qt-6.8.2-mingw")
set(CMAKE_FIND_ROOT_PATH /usr/${compiler} "${TREEMD_WINDOWS_LIBRARIES}" "${TREEMD_WINDOWS_CURL}" "${TREEMD_WINDOWS_QT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# The tools of Qt that run while the program is built are those of this computer; they have to be of the same version.
set(QT_HOST_PATH /usr CACHE PATH "Where Qt for this computer is")
file(GLOB TREEMD_HOST_QT "${QT_HOST_PATH}/lib/cmake/Qt6HostInfo" "${QT_HOST_PATH}/lib/*/cmake/Qt6HostInfo")
if(TREEMD_HOST_QT)
    list(GET TREEMD_HOST_QT 0 TREEMD_HOST_QT)
    get_filename_component(TREEMD_HOST_QT "${TREEMD_HOST_QT}" DIRECTORY)
    set(QT_HOST_PATH_CMAKE_DIR "${TREEMD_HOST_QT}" CACHE PATH "Its files for CMake")
endif()
