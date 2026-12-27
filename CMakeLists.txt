cmake_minimum_required(VERSION 3.25)

project(tree-md VERSION 0.7.0 DESCRIPTION "Markdown notes in trees" LANGUAGES C CXX)
if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(TREEMD_BUILD_APP "Build the desktop application (needs Qt 6)" ON)
if(EMSCRIPTEN)
    option(TREEMD_BUILD_TESTS "Build the tests of the core library" OFF)
else()
    option(TREEMD_BUILD_TESTS "Build the tests of the core library" ON)
endif()
set(TREEMD_GOOGLETEST_ROOT "$ENV{HOME}/deps/googletest-v1.15.2" CACHE PATH "googletest source checkout, used when none is installed")

set(TREEMD_TEST_ROOT "${CMAKE_CURRENT_SOURCE_DIR}" CACHE STRING "Where the tests find this directory when they run; . if they are started in it on another computer")

add_library(treemd_flags INTERFACE)
target_compile_options(treemd_flags INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Woverloaded-virtual -g)

# --- third party -----------------------------------------------------------------------------
if(EMSCRIPTEN)
    # A page, see tools/build_for_browser.sh. The browser asks servers itself, so there is no libcurl; the two others are
    # compiled from their sources, which tools/fetch_sources.sh browser gets.
    set(TREEMD_SQLITE_ROOT "$ENV{HOME}/deps/sqlite-amalgamation-3550000" CACHE PATH "The amalgamation of SQLite")
    set(TREEMD_JSON_ROOT "$ENV{HOME}/deps/nlohmann_json-v3.11.3" CACHE PATH "Source checkout of nlohmann/json")
    foreach(needed "${TREEMD_SQLITE_ROOT}/sqlite3.c" "${TREEMD_JSON_ROOT}/single_include/nlohmann/json.hpp")
        if(NOT EXISTS "${needed}")
            message(FATAL_ERROR "tree-md: ${needed} is missing; tools/fetch_sources.sh browser gets it")
        endif()
    endforeach()
    add_library(treemd_sqlite STATIC "${TREEMD_SQLITE_ROOT}/sqlite3.c")
    target_include_directories(treemd_sqlite SYSTEM PUBLIC "${TREEMD_SQLITE_ROOT}")
    # One page has the database alone, and its files have no memory to share.
    target_compile_definitions(treemd_sqlite PUBLIC SQLITE_ENABLE_FTS5 SQLITE_THREADSAFE=0 SQLITE_OMIT_WAL SQLITE_OMIT_LOAD_EXTENSION)
    target_compile_options(treemd_sqlite PRIVATE -w)
    add_library(SQLite::SQLite3 ALIAS treemd_sqlite)
    add_library(treemd_json INTERFACE)
    target_include_directories(treemd_json SYSTEM INTERFACE "${TREEMD_JSON_ROOT}/single_include")
    add_library(nlohmann_json::nlohmann_json ALIAS treemd_json)
    target_compile_options(treemd_flags INTERFACE -fexceptions -g0)
else()
    find_package(SQLite3 REQUIRED)
    find_package(CURL REQUIRED)
    find_package(nlohmann_json 3.11 REQUIRED)
endif()

add_library(treemd_md4c STATIC third_party/md4c/md4c.c)
target_include_directories(treemd_md4c SYSTEM PUBLIC third_party/md4c)

# WebP and SVG, which Qt reads only with modules that are not everywhere.
file(GLOB webp_sources third_party/libwebp/src/*/*.c)
add_library(treemd_webp STATIC ${webp_sources})
target_include_directories(treemd_webp SYSTEM PUBLIC third_party/libwebp third_party/libwebp/src)
target_compile_options(treemd_webp PRIVATE -w)
file(GLOB svg_sources third_party/lunasvg/source/*.cpp third_party/lunasvg/plutovg/source/*.c)
add_library(treemd_svg STATIC ${svg_sources})
target_include_directories(treemd_svg SYSTEM PUBLIC third_party/lunasvg/include PRIVATE third_party/lunasvg/source third_party/lunasvg/plutovg/include)
target_compile_definitions(treemd_svg PUBLIC LUNASVG_BUILD_STATIC PRIVATE LUNASVG_BUILD PLUTOVG_BUILD PLUTOVG_BUILD_STATIC)
target_compile_options(treemd_svg PRIVATE -w)

add_library(treemd_monocypher STATIC third_party/monocypher/monocypher.c)
target_include_directories(treemd_monocypher SYSTEM PUBLIC third_party/monocypher)

file(GLOB hunspell_sources third_party/hunspell/*.cxx)
add_library(treemd_hunspell STATIC ${hunspell_sources})
target_include_directories(treemd_hunspell SYSTEM PUBLIC third_party/hunspell)
target_compile_definitions(treemd_hunspell PUBLIC HUNSPELL_STATIC)
target_compile_options(treemd_hunspell PRIVATE -w)

# --- core: storage, links, markdown model; no user interface ---------------------------------
add_library(treemd_core STATIC
    src/core/CodeRun.cpp
    src/core/Connections.cpp
    src/core/Ai.cpp
    src/core/AiAgent.cpp
    src/core/AiHttp.cpp
    src/core/AiProposals.cpp
    src/core/AiTalk.cpp
    src/core/AiTools.cpp
    src/core/Api.cpp
    src/core/ApiScript.cpp
    src/core/Attachments.cpp
    src/core/Backup.cpp
    src/core/FullBackup.cpp
    src/core/Calendar.cpp
    src/core/CodeColors.cpp
    src/core/Database.cpp
    src/core/Diff.cpp
    src/core/EmojiText.cpp
    src/core/Graph.cpp
    src/core/Help.cpp
    src/core/HelpText.cpp
    src/core/Http.cpp
    src/core/Inbox.cpp
    src/core/Markdown.cpp
    src/core/MarkdownEdit.cpp
    src/core/MarkdownExport.cpp
    src/core/HtmlToMarkdown.cpp
    src/core/Pdf.cpp
    src/core/Picture.cpp
    src/core/PictureEdit.cpp
    src/core/TableText.cpp
    src/core/Platform.cpp
    src/core/Process.cpp
    src/core/NoteTable.cpp
    src/core/Query.cpp
    src/core/QueryParts.cpp
    src/core/Secrets.cpp
    src/core/Settings.cpp
    src/core/SheetChart.cpp
    src/core/SheetFormula.cpp
    src/core/SheetFunctions.cpp
    src/core/SheetValue.cpp
    src/core/Sheets.cpp
    src/core/Sources.cpp
    src/core/Spelling.cpp
    src/core/Store.cpp
    src/core/StoreNames.cpp
    src/core/TableEdit.cpp
    src/core/Tasks.cpp
    src/core/Templates.cpp
    src/core/Update.cpp
    src/core/Upkeep.cpp
    src/core/VaultCheck.cpp
    src/core/Util.cpp
    src/core/Vault.cpp
    src/core/WebExport.cpp
    src/core/WebPicture.cpp
    src/core/WikiLink.cpp
    src/core/Zip.cpp)
target_include_directories(treemd_core PUBLIC src)
set_source_files_properties(src/core/Util.cpp PROPERTIES COMPILE_DEFINITIONS "TREEMD_VERSION=\"${PROJECT_VERSION}\"")
if(WIN32)
    target_link_libraries(treemd_core PUBLIC bcrypt)
endif()
target_link_libraries(treemd_core PUBLIC SQLite::SQLite3 PRIVATE treemd_md4c treemd_hunspell treemd_monocypher treemd_webp treemd_svg nlohmann_json::nlohmann_json treemd_flags)
if(EMSCRIPTEN)
    # What a browser does in another way.
    set_source_files_properties(src/core/AiHttp.cpp src/core/Http.cpp src/core/Process.cpp PROPERTIES HEADER_FILE_ONLY ON)
    target_sources(treemd_core PRIVATE src/browser/AiHttp.cpp src/browser/Browser.cpp src/browser/Http.cpp src/browser/Process.cpp)
    target_compile_options(treemd_hunspell PRIVATE -fexceptions)
    target_compile_options(treemd_svg PRIVATE -fexceptions)
else()
    target_link_libraries(treemd_core PRIVATE CURL::libcurl)
endif()

# --- the application --------------------------------------------------------------------------
if(TREEMD_BUILD_APP)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets)

    # Everything but the start of the program, so that the tests can use the window.
    file(GLOB ui_sources CONFIGURE_DEPENDS src/ui/*.cpp src/ui/*.hpp)
    add_library(treemd_ui STATIC ${ui_sources})
    target_link_libraries(treemd_ui PUBLIC treemd_core Qt6::Widgets PRIVATE nlohmann_json::nlohmann_json treemd_flags)
    target_compile_definitions(treemd_ui PUBLIC QT_NO_KEYWORDS QT_NO_FOREACH PRIVATE TREEMD_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/third_party/noto-emoji")

    add_executable(tree-md src/main.cpp)
    target_link_libraries(tree-md PRIVATE treemd_ui treemd_flags)
    if(WIN32)
        target_link_libraries(treemd_ui PUBLIC winmm)
        configure_file(packaging/windows/tree-md.rc.in tree-md.rc @ONLY)
        target_sources(tree-md PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/tree-md.rc")
        set_target_properties(tree-md PROPERTIES WIN32_EXECUTABLE ON)
    endif()
    add_custom_command(TARGET tree-md POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/noto-emoji/NotoEmoji-Regular.ttf" "$<TARGET_FILE_DIR:tree-md>/fonts/NotoEmoji-Regular.ttf"
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dictionaries" "$<TARGET_FILE_DIR:tree-md>/dictionaries")

    # --- the packages: `cpack` in the build directory writes them to dist/ ----------------------------------------------
    if(NOT EMSCRIPTEN AND (MINGW OR (UNIX AND NOT APPLE)))
        if(MINGW)
            # Everything in one folder that can lie anywhere.
            set(program .)
            set(data .)
            set(documents .)
        else()
            set(program bin)
            set(data share/tree-md)
            set(documents share/doc/tree-md)
        endif()
        install(TARGETS tree-md RUNTIME DESTINATION ${program} COMPONENT tree-md)
        install(FILES third_party/noto-emoji/NotoEmoji-Regular.ttf DESTINATION ${data}/fonts COMPONENT tree-md)
        install(DIRECTORY third_party/dictionaries DESTINATION ${data} COMPONENT tree-md)
        install(FILES README.md CHANGELOG.md LICENSE DESTINATION ${documents} COMPONENT tree-md)
        install(FILES docs/screenshot.png docs/internal-api.md DESTINATION ${documents}/docs COMPONENT tree-md)
        # What is built into the program; those of the libraries beside it are added below.
        foreach(licence md4c/LICENSE.md=md4c.md libwebp/COPYING=libwebp.txt libwebp/PATENTS=libwebp-PATENTS.txt lunasvg/LICENSE=lunasvg.txt
                lunasvg/plutovg/LICENSE=plutovg.txt lunasvg/plutovg/source/FTL.TXT=plutovg-FreeType.txt hunspell/license.hunspell=hunspell.txt
                hunspell/COPYING.MPL=hunspell-MPL.txt monocypher/LICENCE.md=monocypher.md noto-emoji/OFL.txt=noto-emoji.txt)
            string(REPLACE "=" ";" licence ${licence})
            list(GET licence 0 file)
            list(GET licence 1 name)
            install(FILES third_party/${file} DESTINATION ${documents}/licenses RENAME ${name} COMPONENT tree-md)
        endforeach()

        set(CPACK_PACKAGE_NAME tree-md)
        set(CPACK_PACKAGE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/dist")
        set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};tree-md;tree-md;/")
        set(CPACK_STRIP_FILES ON)
        if(MINGW)
            # The libraries of Qt with their plugins, and those of the compiler, are put beside the program by
            # tools/package_windows.sh, which knows where they are.
            get_filename_component(curl_directory "${CURL_LIBRARY}" DIRECTORY)
            install(FILES "${curl_directory}/../bin/libcurl-x64.dll" DESTINATION . COMPONENT tree-md)
            install(FILES "${curl_directory}/../COPYING.txt" DESTINATION licenses RENAME curl.txt COMPONENT tree-md)
            install(DIRECTORY "${curl_directory}/../dep/" DESTINATION licenses/curl COMPONENT tree-md FILES_MATCHING PATTERN "LICENSE*" PATTERN "COPYING*")
            install(DIRECTORY "${CMAKE_BINARY_DIR}/runtime/" DESTINATION . COMPONENT tree-md)
            set(CPACK_GENERATOR ZIP)
            set(CPACK_PACKAGE_FILE_NAME "tree-md-${PROJECT_VERSION}-windows-x86_64")
        else()
            install(FILES packaging/tree-md.desktop DESTINATION share/applications COMPONENT tree-md)
            install(FILES packaging/tree-md.svg DESTINATION share/icons/hicolor/scalable/apps COMPONENT tree-md)
            install(FILES packaging/removed-since-0.5.0.txt packaging/debian/copyright DESTINATION ${documents} COMPONENT tree-md)
            # The libraries of Qt are those of the system.
            set(CPACK_GENERATOR "TGZ;DEB")
            set(CPACK_PACKAGE_FILE_NAME "tree-md-${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
            set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
            set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT) # tree-md_<version>_amd64.deb
            set(CPACK_DEBIAN_PACKAGE_MAINTAINER "libcna <libcna@users.noreply.github.com>")
            set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/libcna/tree-md")
            set(CPACK_DEBIAN_PACKAGE_SECTION editors)
            set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Editor for markdown notes in trees")
            set(CPACK_PACKAGE_DESCRIPTION "Tree MD keeps markdown notes in trees, with tabs, a preview, links between
notes, tags, tasks, reminders and a fast search. The notes are in one SQLite
database.")
            # What the program is linked with is found by dpkg-shlibdeps; Qt loads the part for Wayland while it runs.
            set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
            set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-wayland, libnotify-bin, xdg-utils")
            set(CPACK_DEBIAN_PACKAGE_SUGGESTS "clang, python3")
        endif()
        include(CPack)
    endif()
endif()

# --- tests ------------------------------------------------------------------------------------
if(TREEMD_BUILD_TESTS)
    enable_testing()
    find_package(GTest QUIET)
    if(NOT GTest_FOUND AND NOT TARGET GTest::gtest_main)
        if(NOT EXISTS "${TREEMD_GOOGLETEST_ROOT}/CMakeLists.txt")
            message(FATAL_ERROR "tree-md: googletest was not found. Install it, pass "
                                "-DTREEMD_GOOGLETEST_ROOT=<checkout> or configure with -DTREEMD_BUILD_TESTS=OFF.")
        endif()
        set(INSTALL_GTEST OFF CACHE BOOL "")
        set(BUILD_GMOCK OFF CACHE BOOL "")
        add_subdirectory("${TREEMD_GOOGLETEST_ROOT}" googletest EXCLUDE_FROM_ALL)
        if(NOT TARGET GTest::gtest_main)
            add_library(GTest::gtest ALIAS gtest)
            add_library(GTest::gtest_main ALIAS gtest_main)
        endif()
    endif()
    add_executable(treemd_tests
        tests/Main.cpp
        tests/AiAgentTests.cpp
        tests/AiTalkTests.cpp
        tests/AiTests.cpp
        tests/ApiTests.cpp
        tests/BackupTests.cpp
        tests/CalendarTests.cpp
        tests/CodeColorsTests.cpp
        tests/CodeRunTests.cpp
        tests/ConnectionsTests.cpp
        tests/DiffTests.cpp
        tests/FullBackupTests.cpp
        tests/GraphTests.cpp
        tests/HelpTests.cpp
        tests/HtmlToMarkdownTests.cpp
        tests/MarkdownEditTests.cpp
        tests/MarkdownExportTests.cpp
        tests/MarkdownTests.cpp
        tests/NameTests.cpp
        tests/PdfTests.cpp
        tests/PictureTests.cpp
        tests/NoteTableTests.cpp
        tests/QueryTests.cpp
        tests/ReleasedVaultTests.cpp
        tests/SecretTests.cpp
        tests/SettingsTests.cpp
        tests/SheetFormulaTests.cpp
        tests/SheetTests.cpp
        tests/SourceTests.cpp
        tests/SpellingTests.cpp
        tests/StoreTests.cpp
        tests/TableEditTests.cpp
        tests/TaskTests.cpp
        tests/TemplateTests.cpp
        tests/UpdateTests.cpp
        tests/UpkeepTests.cpp
        tests/VaultTests.cpp
        tests/WebExportTests.cpp
        tests/WebPictureTests.cpp
        tests/WikiLinkTests.cpp)
    target_link_libraries(treemd_tests PRIVATE treemd_core nlohmann_json::nlohmann_json GTest::gtest_main treemd_flags)
    target_compile_definitions(treemd_tests PRIVATE TREEMD_TEST_DATA="${TREEMD_TEST_ROOT}/tests/data" TREEMD_DICTIONARIES="${TREEMD_TEST_ROOT}/third_party/dictionaries")
    if(MINGW)
        target_link_options(treemd_tests PRIVATE -static)
        target_link_libraries(treemd_tests PRIVATE ws2_32) # tests/LocalServer.hpp
    endif()
    add_test(NAME treemd_tests COMMAND treemd_tests)

    if(TREEMD_BUILD_APP)
        # The whole window without a display; the test plays the user.
        file(GLOB ui_tests CONFIGURE_DEPENDS tests/ui/*.cpp tests/ui/*.hpp)
        add_executable(treemd_ui_tests ${ui_tests})
        target_compile_definitions(treemd_ui_tests PRIVATE TREEMD_DICTIONARIES="${TREEMD_TEST_ROOT}/third_party/dictionaries" TREEMD_TEST_DATA="${TREEMD_TEST_ROOT}/tests/data")
        find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
        target_link_libraries(treemd_ui_tests PRIVATE treemd_ui Qt6::Test GTest::gtest treemd_flags)
        if(MINGW)
            target_link_libraries(treemd_ui_tests PRIVATE ws2_32) # tests/LocalServer.hpp
        endif()
        add_test(NAME treemd_ui_tests COMMAND treemd_ui_tests)
        set_tests_properties(treemd_ui_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()
