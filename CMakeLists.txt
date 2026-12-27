cmake_minimum_required(VERSION 3.25)

project(tree-md VERSION 0.6.0 DESCRIPTION "Markdown notes in trees" LANGUAGES C CXX)
if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Programs that link libcna.so are linked with -z nocopyreloc, which needs position independent code.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(TREEMD_BUILD_APP "Build the desktop application (needs CNAUI and CNA)" ON)
if(EMSCRIPTEN)
    option(TREEMD_BUILD_TESTS "Build the tests of the core library" OFF)
else()
    option(TREEMD_BUILD_TESTS "Build the tests of the core library" ON)
endif()
set(TREEMD_CNAUI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../cna-ui" CACHE PATH "CNAUI source checkout")
set(TREEMD_GOOGLETEST_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../cna/vendor/googletest" CACHE PATH "googletest source checkout, used when none is installed")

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

# WebP and SVG, which CNAUI cannot read.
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
    src/core/MemoryGalaxy.cpp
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
    if(NOT EXISTS "${TREEMD_CNAUI_ROOT}/CMakeLists.txt")
        message(FATAL_ERROR "tree-md: CNAUI was not found at '${TREEMD_CNAUI_ROOT}'. Clone it next to this "
                            "repository or pass -DTREEMD_CNAUI_ROOT=<path>.")
    endif()
    # The renderers CNAUI is tested with: OpenGL ES 3 on the screen, SOFTWARE where there is none.
    # Drivers for Windows all have OpenGL 3.3, but not all have OpenGL ES.
    if(EMSCRIPTEN)
        set(CNA_GRAPHICS_RENDERER WEBGL2 CACHE STRING "Default CNA renderer")
    elseif(WIN32)
        set(CNA_GRAPHICS_RENDERER OPENGL33 CACHE STRING "Default CNA renderer")
        set(CNA_GRAPHICS_RENDERERS "OPENGL33;OPENGLES3;SOFTWARE" CACHE STRING "Linked CNA renderers")
    else()
        set(CNA_GRAPHICS_RENDERER OPENGLES3 CACHE STRING "Default CNA renderer")
        set(CNA_GRAPHICS_RENDERERS "OPENGLES3;SOFTWARE" CACHE STRING "Linked CNA renderers")
    endif()
    if(EMSCRIPTEN)
        set(CNAUI_WEB_SHELL "${CMAKE_CURRENT_SOURCE_DIR}/packaging/browser/page.html" CACHE FILEPATH "The page around the application")
    endif()
    add_subdirectory("${TREEMD_CNAUI_ROOT}" cna-ui EXCLUDE_FROM_ALL)

    # Everything but the start of the program, so that the tests can use the window without a display.
    add_library(treemd_ui STATIC
        src/ui/AiDialogs.cpp
        src/ui/ApiConsole.cpp
        src/ui/Breadcrumbs.cpp
        src/ui/CalendarDialog.cpp
        src/ui/CaptureApp.cpp
        src/ui/Completion.cpp
        src/ui/Dialogs.cpp
        src/ui/Emoji.cpp
        src/ui/FileBrowser.cpp
        src/ui/FullBackupDialogs.cpp
        src/ui/GraphDialog.cpp
        src/ui/HistoryDialog.cpp
        src/ui/LookDialog.cpp
        src/ui/MainWindow.cpp
        src/ui/MarkdownView.cpp
        src/ui/MemoryGalaxyDialog.cpp
        src/ui/PdfDialog.cpp
        src/ui/PictureViewer.cpp
        src/ui/PreviewSelection.cpp
        src/ui/NotePage.cpp
        src/ui/NoteTree.cpp
        src/ui/RunPane.cpp
        src/ui/SecretDialogs.cpp
        src/ui/SettingsDialog.cpp
        src/ui/QueryDialog.cpp
        src/ui/SheetChart.cpp
        src/ui/SheetDialogs.cpp
        src/ui/SheetGrid.cpp
        src/ui/SheetPage.cpp
        src/ui/SidePanels.cpp
        src/ui/WantedPanel.cpp
        src/ui/TaskDialogs.cpp
        src/ui/TaskViews.cpp
        src/ui/UpkeepDialogs.cpp
        src/ui/VaultChooser.cpp
        src/ui/WebPictures.cpp
        src/ui/SourceDialogs.cpp
        src/ui/SpellMarks.cpp
        src/ui/Style.cpp
        src/ui/TalkDialog.cpp)
    target_link_libraries(treemd_ui PUBLIC treemd_core cnaui::controls cnaui::application PRIVATE cnaui_harfbuzz treemd_flags)
    target_compile_definitions(treemd_ui PRIVATE TREEMD_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/third_party/noto-emoji")

    add_executable(tree-md src/ui/App.cpp src/main.cpp)
    target_link_libraries(tree-md PRIVATE treemd_ui cnaui::cnaui treemd_flags)
    cna_deploy_runtime(tree-md)
    # CNAUI hands over plain text of the clipboard only. Pictures are asked of SDL, which CNA has made known by now.
    find_package(SDL3 CONFIG QUIET)
    if(TARGET SDL3::SDL3)
        target_link_libraries(tree-md PRIVATE SDL3::SDL3)
        target_compile_definitions(tree-md PRIVATE TREEMD_HAS_SDL3=1)
    else()
        message(STATUS "tree-md: SDL3 was not found, so pictures cannot be pasted")
    endif()
    if(WIN32)
        configure_file(packaging/windows/tree-md.rc.in tree-md.rc @ONLY)
        target_sources(tree-md PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/tree-md.rc")
        cna_windows_gui_executable(tree-md)
        if(MINGW)
            target_link_options(tree-md PRIVATE -static) # the libraries of the compiler; those of others are named as DLLs
        endif()
    endif()
    if(EMSCRIPTEN)
        cnaui_web_application(tree-md)
        target_sources(tree-md PRIVATE src/browser/Clipboard.cpp)
        set_target_properties(tree-md PROPERTIES OUTPUT_NAME index)
        set(browser_functions ccall FS IDBFS HEAPU8 addRunDependency removeRunDependency)
        list(JOIN browser_functions "," browser_functions)
        target_link_options(tree-md PRIVATE -lidbfs.js "-sEXPORTED_RUNTIME_METHODS=${browser_functions}" "-sEXPORTED_FUNCTIONS=_main,_malloc,_free"
            -sSTACK_SIZE=4194304 -sASYNCIFY_STACK_SIZE=1048576 -sINITIAL_MEMORY=134217728 -sMAXIMUM_MEMORY=4294967296
            "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/third_party/noto-emoji/NotoEmoji-Regular.ttf@/tree-md/fonts/NotoEmoji-Regular.ttf"
            "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/third_party/dejavu/DejaVuSansMono.ttf@/usr/share/fonts/DejaVuSansMono.ttf"
            "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/third_party/dictionaries@/tree-md/dictionaries")
    endif()
    add_custom_command(TARGET tree-md POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/noto-emoji/NotoEmoji-Regular.ttf" "$<TARGET_FILE_DIR:tree-md>/fonts/NotoEmoji-Regular.ttf"
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${CMAKE_CURRENT_SOURCE_DIR}/third_party/dictionaries" "$<TARGET_FILE_DIR:tree-md>/dictionaries")

    # --- the package: `cpack` in the build directory writes dist/tree-md-<version>-<system>.tar.gz ---------------------
    # It has the libraries of CNA and SDL with it and does not need the build directory. They are in a directory of their
    # own, because the package may be unpacked over one with other programs, such as ~/.local.
    if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN AND TARGET cna_shared)
        set_target_properties(tree-md PROPERTIES INSTALL_RPATH "$ORIGIN/../lib/tree-md")
        set_target_properties(cna_shared PROPERTIES INSTALL_RPATH "$ORIGIN")
        install(TARGETS tree-md RUNTIME DESTINATION bin COMPONENT tree-md)
        install(TARGETS cna_shared LIBRARY DESTINATION lib/tree-md COMPONENT tree-md NAMELINK_COMPONENT tree-md-development)
        # The libraries that CNA has built for itself; those of the system may be others, or missing.
        foreach(library libSDL3.so.0 libSDL3_mixer.so.0)
            set(built "${CMAKE_BINARY_DIR}/cna-sdl-prebuilt/install/lib/${library}")
            install(CODE "
                file(REAL_PATH \"${built}\" file)
                if(NOT EXISTS \"\${file}\")
                    message(FATAL_ERROR \"tree-md: ${built} is missing, so the package would not run\")
                endif()
                file(INSTALL \"\${file}\" DESTINATION \"\${CMAKE_INSTALL_PREFIX}/lib/tree-md\" RENAME ${library})" COMPONENT tree-md)
        endforeach()
        install(FILES third_party/noto-emoji/NotoEmoji-Regular.ttf DESTINATION share/tree-md/fonts COMPONENT tree-md)
        install(DIRECTORY third_party/dictionaries DESTINATION share/tree-md COMPONENT tree-md)
        install(FILES packaging/tree-md.desktop DESTINATION share/applications COMPONENT tree-md)
        install(FILES packaging/tree-md.svg DESTINATION share/icons/hicolor/scalable/apps COMPONENT tree-md)
        install(FILES README.md CHANGELOG.md LICENSE packaging/removed-since-0.5.0.txt DESTINATION share/doc/tree-md COMPONENT tree-md)
        install(FILES docs/screenshot.png docs/internal-api.md DESTINATION share/doc/tree-md/docs COMPONENT tree-md)
        install(FILES third_party/md4c/LICENSE.md DESTINATION share/doc/tree-md/licenses RENAME md4c.md COMPONENT tree-md)
        install(FILES third_party/libwebp/COPYING DESTINATION share/doc/tree-md/licenses RENAME libwebp.txt COMPONENT tree-md)
        install(FILES third_party/libwebp/PATENTS DESTINATION share/doc/tree-md/licenses RENAME libwebp-PATENTS.txt COMPONENT tree-md)
        install(FILES third_party/lunasvg/LICENSE DESTINATION share/doc/tree-md/licenses RENAME lunasvg.txt COMPONENT tree-md)
        install(FILES third_party/lunasvg/plutovg/LICENSE DESTINATION share/doc/tree-md/licenses RENAME plutovg.txt COMPONENT tree-md)
        install(FILES third_party/lunasvg/plutovg/source/FTL.TXT DESTINATION share/doc/tree-md/licenses RENAME plutovg-FreeType.txt COMPONENT tree-md)
        install(FILES third_party/hunspell/license.hunspell DESTINATION share/doc/tree-md/licenses RENAME hunspell.txt COMPONENT tree-md)
        install(FILES third_party/hunspell/COPYING.MPL DESTINATION share/doc/tree-md/licenses RENAME hunspell-MPL.txt COMPONENT tree-md)
        install(FILES third_party/monocypher/LICENCE.md DESTINATION share/doc/tree-md/licenses RENAME monocypher.md COMPONENT tree-md)
        install(FILES third_party/noto-emoji/OFL.txt DESTINATION share/doc/tree-md/licenses RENAME noto-emoji.txt COMPONENT tree-md)
        install(DIRECTORY "${CMAKE_BINARY_DIR}/cna-sdl-prebuilt/install/share/licenses/" DESTINATION share/doc/tree-md/licenses COMPONENT tree-md)
        set(CPACK_GENERATOR "TGZ;DEB")
        set(CPACK_PACKAGE_NAME tree-md)
        set(CPACK_PACKAGE_FILE_NAME "tree-md-${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
        set(CPACK_PACKAGE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/dist")
        set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};tree-md;tree-md;/") # nothing of the headers of CNAUI
        set(CPACK_STRIP_FILES ON)
        # The package for Debian and its relatives. What the program is linked with is found by dpkg-shlibdeps; SDL loads
        # the libraries of the desktop while it runs, so they have to be named.
        set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
        set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT) # tree-md_<version>_amd64.deb
        set(CPACK_DEBIAN_PACKAGE_MAINTAINER "libcna <libcna@users.noreply.github.com>")
        set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/libcna/tree-md")
        set(CPACK_DEBIAN_PACKAGE_SECTION editors)
        set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Editor for markdown notes in trees")
        set(CPACK_PACKAGE_DESCRIPTION "Tree MD keeps markdown notes in trees, with tabs, a preview, links between
notes, tags, tasks, reminders and a fast search. The notes are in one SQLite
database.")
        set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
        set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS "${CMAKE_BINARY_DIR}/cna-sdl-prebuilt/install/lib" "${CMAKE_BINARY_DIR}/cna-ui/CNA")
        set(CPACK_DEBIAN_PACKAGE_DEPENDS "libx11-6, libxext6, libxcursor1, libxi6, libxrandr2, libgl1, libegl1")
        set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "libnotify-bin, xdg-utils, libwayland-client0, libwayland-egl1, libwayland-cursor0, libxkbcommon0, libdecor-0-0, libpulse0")
        set(CPACK_DEBIAN_PACKAGE_SUGGESTS "clang, python3")
        install(FILES packaging/debian/copyright DESTINATION share/doc/tree-md COMPONENT tree-md)
        include(CPack)
    elseif(MINGW)
        # Everything in one folder that can lie anywhere.
        install(TARGETS tree-md RUNTIME DESTINATION . COMPONENT tree-md)
        get_filename_component(curl_directory "${CURL_LIBRARY}" DIRECTORY)
        install(FILES "${curl_directory}/../bin/libcurl-x64.dll" DESTINATION . COMPONENT tree-md)
        install(FILES "${curl_directory}/../COPYING.txt" DESTINATION licenses RENAME curl.txt COMPONENT tree-md)
        install(DIRECTORY "${curl_directory}/../dep/" DESTINATION licenses/curl COMPONENT tree-md FILES_MATCHING PATTERN "LICENSE*" PATTERN "COPYING*")
        install(FILES "${CMAKE_BINARY_DIR}/cna-sdl-prebuilt/install/bin/SDL3.dll" "${CMAKE_BINARY_DIR}/cna-sdl-prebuilt/install/bin/SDL3_mixer.dll" DESTINATION . COMPONENT tree-md)
        install(FILES third_party/noto-emoji/NotoEmoji-Regular.ttf DESTINATION fonts COMPONENT tree-md)
        install(FILES README.md CHANGELOG.md LICENSE DESTINATION . COMPONENT tree-md)
        install(FILES docs/screenshot.png docs/internal-api.md DESTINATION docs COMPONENT tree-md)
        install(FILES third_party/md4c/LICENSE.md DESTINATION licenses RENAME md4c.md COMPONENT tree-md)
        install(FILES third_party/libwebp/COPYING DESTINATION licenses RENAME libwebp.txt COMPONENT tree-md)
        install(FILES third_party/libwebp/PATENTS DESTINATION licenses RENAME libwebp-PATENTS.txt COMPONENT tree-md)
        install(FILES third_party/lunasvg/LICENSE DESTINATION licenses RENAME lunasvg.txt COMPONENT tree-md)
        install(FILES third_party/lunasvg/plutovg/LICENSE DESTINATION licenses RENAME plutovg.txt COMPONENT tree-md)
        install(FILES third_party/lunasvg/plutovg/source/FTL.TXT DESTINATION licenses RENAME plutovg-FreeType.txt COMPONENT tree-md)
        install(DIRECTORY third_party/dictionaries DESTINATION . COMPONENT tree-md)
        install(FILES third_party/hunspell/license.hunspell DESTINATION licenses RENAME hunspell.txt COMPONENT tree-md)
        install(FILES third_party/hunspell/COPYING.MPL DESTINATION licenses RENAME hunspell-MPL.txt COMPONENT tree-md)
        install(FILES third_party/monocypher/LICENCE.md DESTINATION licenses RENAME monocypher.md COMPONENT tree-md)
        install(FILES third_party/noto-emoji/OFL.txt DESTINATION licenses RENAME noto-emoji.txt COMPONENT tree-md)
        install(DIRECTORY "${CMAKE_BINARY_DIR}/cna-sdl-prebuilt/install/share/licenses/" DESTINATION licenses COMPONENT tree-md)
        set(CPACK_GENERATOR ZIP)
        set(CPACK_PACKAGE_NAME tree-md)
        set(CPACK_PACKAGE_FILE_NAME "tree-md-${PROJECT_VERSION}-windows-x86_64")
        set(CPACK_PACKAGE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/dist")
        set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};tree-md;tree-md;/")
        set(CPACK_STRIP_FILES ON)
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
        tests/MemoryGalaxyTests.cpp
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
        # The whole window in a host of CNAUI that has no display; the test plays the user.
        add_executable(treemd_ui_tests src/ui/App.cpp tests/ui/AppTests.cpp tests/ui/MainWindowTests.cpp tests/ui/MarkdownViewTests.cpp tests/ui/MemoryGalaxyDialogTests.cpp tests/ui/SheetPageTests.cpp)
        target_compile_definitions(treemd_ui_tests PRIVATE TREEMD_DICTIONARIES="${TREEMD_TEST_ROOT}/third_party/dictionaries" TREEMD_TEST_DATA="${TREEMD_TEST_ROOT}/tests/data")
        target_link_libraries(treemd_ui_tests PRIVATE treemd_ui GTest::gtest_main treemd_flags)
        if(MINGW)
            target_link_options(treemd_ui_tests PRIVATE -static)
            target_link_libraries(treemd_ui_tests PRIVATE ws2_32) # tests/LocalServer.hpp
        endif()
        add_test(NAME treemd_ui_tests COMMAND treemd_ui_tests)
    endif()
endif()
