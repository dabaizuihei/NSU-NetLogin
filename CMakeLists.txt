cmake_minimum_required(VERSION 3.16)

# wxWidgets 3.2.x declares cmake_minimum_required(VERSION 3.0); keep it working on CMake 4+.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.0)
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
endif()

cmake_policy(SET CMP0091 NEW)
project(NSU-NetLogin VERSION 2.1.2 LANGUAGES C CXX)
if(APPLE)
    enable_language(OBJCXX)
    enable_language(OBJC)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)
endif()

option(NSU_BUILD_GUI "Build the native wxWidgets GUI" ON)
option(NSU_BUILD_TESTS "Register CTest tests for the CLI self-test" ON)
option(NSU_UNIVERSAL "Build universal macOS binaries (arm64 + x86_64)" OFF)
set(NSU_WX_SOURCE_DIR "" CACHE PATH "Path to a local wxWidgets 3.2 source tree (empty = fetch v3.2.6)")

if(APPLE)
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "" FORCE)
    endif()
endif()
if(APPLE AND NSU_UNIVERSAL)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()

if(WIN32)
    enable_language(RC)
endif()

# ----------------------------------------------------------------------------- core

set(NSU_CORE_SOURCES
    src/core/util.c
    src/core/json.c
    src/core/crypto.c
    src/core/config.c
    src/core/transport.c
    src/core/adapters.c
    src/core/network.c
    src/core/instance.c
    src/core/tests.c
    src/core/update.c
)
if(WIN32)
    list(APPEND NSU_CORE_SOURCES src/core/update_win.c)
elseif(APPLE)
    list(APPEND NSU_CORE_SOURCES src/core/update_macos.m)
else()
    list(APPEND NSU_CORE_SOURCES src/core/update_linux.c)
endif()
if(WIN32)
    list(APPEND NSU_CORE_SOURCES src/core/autostart_win.c)
else()
    list(APPEND NSU_CORE_SOURCES src/core/autostart_posix.c)
endif()

add_library(nsu_core STATIC ${NSU_CORE_SOURCES})
target_include_directories(nsu_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/core")

# Package asset suffix for update matching (version number comes from PROJECT_VERSION single source).
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}-${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" NSU_CPU_HINT)
if(WIN32)
    if(NSU_CPU_HINT MATCHES "arm64")
        set(NSU_PKG_ASSET_KEY "windows-arm64-setup.exe")
    else()
        set(NSU_PKG_ASSET_KEY "windows-x64-setup.exe")
    endif()
elseif(APPLE)
    set(NSU_PKG_ASSET_KEY "macos-universal.dmg")
else()
    if(NSU_CPU_HINT MATCHES "aarch64|arm64")
        set(NSU_PKG_ASSET_KEY "linux-arm64.AppImage")
    else()
        set(NSU_PKG_ASSET_KEY "linux-x86_64.AppImage")
    endif()
endif()
string(REPLACE "." "," NSU_VERSION_COMMA "${PROJECT_VERSION}")
target_compile_definitions(nsu_core PUBLIC
    NSU_VERSION="${PROJECT_VERSION}"
    NSU_UPDATE_ASSET_KEY="${NSU_PKG_ASSET_KEY}")

if(WIN32)
    target_compile_definitions(nsu_core PUBLIC _CRT_SECURE_NO_WARNINGS _WIN32_WINNT=0x0601 WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(nsu_core PUBLIC
        ws2_32 iphlpapi crypt32 bcrypt advapi32 shell32 ole32 oleaut32 uuid taskschd winhttp)
else()
    target_compile_definitions(nsu_core PUBLIC _DEFAULT_SOURCE)
endif()

if(APPLE)
    target_link_libraries(nsu_core PUBLIC "-framework Foundation")
endif()

if(MSVC)
    target_compile_options(nsu_core PRIVATE /utf-8 /W3)
else()
    target_compile_options(nsu_core PRIVATE -Wall -Wextra)
endif()

# ------------------------------------------------------------------------------ cli

add_executable(nsu src/cli/nsu.c)
target_link_libraries(nsu PRIVATE nsu_core)
if(MSVC)
    target_compile_options(nsu PRIVATE /utf-8 /W3)
else()
    target_compile_options(nsu PRIVATE -Wall -Wextra)
endif()

# ----------------------------------------------------------------------------- gui

if(NSU_BUILD_GUI)
    set(wxBUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(wxBUILD_MONOLITHIC OFF CACHE BOOL "" FORCE)
    set(wxBUILD_TESTS OFF CACHE STRING "" FORCE)
    set(wxBUILD_SAMPLES OFF CACHE STRING "" FORCE)
    set(wxBUILD_DEMOS OFF CACHE BOOL "" FORCE)
    set(wxBUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
    set(wxBUILD_INSTALL OFF CACHE BOOL "" FORCE)
    if(MSVC)
        set(wxBUILD_USE_STATIC_RUNTIME ON CACHE BOOL "" FORCE)
    endif()

    # Keep only wx::base + wx::core: no image codecs, webview, media, html/xrc, aui, etc.
    set(wxUSE_WEBVIEW OFF CACHE BOOL "" FORCE)
    set(wxUSE_WEBVIEW_WEBKIT OFF CACHE BOOL "" FORCE)
    set(wxUSE_WEBVIEW_EDGE OFF CACHE BOOL "" FORCE)
    set(wxUSE_WEBVIEW_IE OFF CACHE BOOL "" FORCE)
    set(wxUSE_MEDIACTRL OFF CACHE BOOL "" FORCE)
    set(wxUSE_HTML OFF CACHE BOOL "" FORCE)
    set(wxUSE_WXHTML_HELP OFF CACHE BOOL "" FORCE)
    set(wxUSE_XRC OFF CACHE BOOL "" FORCE)
    set(wxUSE_XML OFF CACHE BOOL "" FORCE)
    set(wxUSE_AUI OFF CACHE BOOL "" FORCE)
    set(wxUSE_RIBBON OFF CACHE BOOL "" FORCE)
    set(wxUSE_PROPGRID OFF CACHE BOOL "" FORCE)
    set(wxUSE_RICHTEXT OFF CACHE BOOL "" FORCE)
    set(wxUSE_STC OFF CACHE BOOL "" FORCE)
    set(wxUSE_OPENGL OFF CACHE BOOL "" FORCE)
    set(wxUSE_GLCANVAS_EGL OFF CACHE BOOL "" FORCE)
    set(wxUSE_SVG OFF CACHE BOOL "" FORCE)
    set(wxUSE_NANOSVG OFF CACHE STRING "" FORCE)
    set(wxUSE_ARTPROVIDER_TANGO OFF CACHE BOOL "" FORCE)
    set(wxUSE_ARTPROVIDER_STD ON CACHE BOOL "" FORCE)
    set(wxUSE_LIBPNG OFF CACHE BOOL "" FORCE)
    set(wxUSE_LIBJPEG OFF CACHE BOOL "" FORCE)
    set(wxUSE_LIBTIFF OFF CACHE BOOL "" FORCE)
    set(wxUSE_ZLIB OFF CACHE BOOL "" FORCE)
    set(wxUSE_EXPAT OFF CACHE BOOL "" FORCE)
    set(wxUSE_LIBLZMA OFF CACHE BOOL "" FORCE)
    set(wxUSE_SECRETSTORE OFF CACHE BOOL "" FORCE)
    set(wxUSE_NOTIFICATION_MESSAGE OFF CACHE BOOL "" FORCE)
    set(wxUSE_SPELLCHECK OFF CACHE BOOL "" FORCE)
    set(wxUSE_SOUND OFF CACHE BOOL "" FORCE)
    set(wxUSE_LIBSDL OFF CACHE BOOL "" FORCE)
    set(wxUSE_LIBNOTIFY OFF CACHE BOOL "" FORCE)
    set(wxUSE_LIBGNOMEVFS OFF CACHE BOOL "" FORCE)
    set(wxUSE_LIBMSPACK OFF CACHE BOOL "" FORCE)
    set(wxUSE_GTKPRINT OFF CACHE BOOL "" FORCE)
    set(wxUSE_XTEST OFF CACHE BOOL "" FORCE)
    set(wxUSE_PRINTING_ARCHITECTURE OFF CACHE BOOL "" FORCE)
    set(wxUSE_POSTSCRIPT OFF CACHE BOOL "" FORCE)
    set(wxUSE_DOC_VIEW_ARCHITECTURE OFF CACHE BOOL "" FORCE)
    set(wxUSE_MDI OFF CACHE BOOL "" FORCE)
    set(wxUSE_MDI_ARCHITECTURE OFF CACHE BOOL "" FORCE)
    set(wxUSE_HELP OFF CACHE BOOL "" FORCE)
    set(wxUSE_MS_HTML_HELP OFF CACHE BOOL "" FORCE)
    set(wxUSE_WEBREQUEST OFF CACHE BOOL "" FORCE)
    set(wxUSE_WEBREQUEST_CURL OFF CACHE BOOL "" FORCE)
    set(wxUSE_FS_INET OFF CACHE BOOL "" FORCE)
    set(wxUSE_REGEX OFF CACHE BOOL "" FORCE)
    set(wxUSE_GIF OFF CACHE BOOL "" FORCE)
    set(wxUSE_TGA OFF CACHE BOOL "" FORCE)
    set(wxUSE_PNM OFF CACHE BOOL "" FORCE)
    set(wxUSE_ACTIVEX OFF CACHE BOOL "" FORCE)
    set(wxUSE_LIBICONV OFF CACHE BOOL "" FORCE)
    set(wxUSE_UNICODE ON CACHE BOOL "" FORCE)
    set(wxUSE_XPM ON CACHE BOOL "" FORCE)
    set(wxUSE_IMAGE ON CACHE BOOL "" FORCE)
    set(wxUSE_TASKBARICON ON CACHE BOOL "" FORCE)
    set(wxUSE_TASKBARICON_BALLOONS OFF CACHE BOOL "" FORCE)

    if(NSU_WX_SOURCE_DIR AND EXISTS "${NSU_WX_SOURCE_DIR}/CMakeLists.txt")
        add_subdirectory("${NSU_WX_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/wxWidgets" EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
            set(NSU_WX_TIMESTAMP_ARG DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        else()
            set(NSU_WX_TIMESTAMP_ARG "")
        endif()
        FetchContent_Declare(wxWidgets
            URL "https://github.com/wxWidgets/wxWidgets/releases/download/v3.2.6/wxWidgets-3.2.6.tar.bz2"
            ${NSU_WX_TIMESTAMP_ARG})
        FetchContent_MakeAvailable(wxWidgets)
    endif()

    set(NSU_GUI_SOURCES
        src/ui/app.cpp
        src/ui/main_frame.cpp
        src/ui/dialogs.cpp
        src/ui/widgets.cpp
    )

    if(APPLE)
        list(APPEND NSU_GUI_SOURCES src/ui/macos_style.mm)
    endif()

    if(WIN32)
        set(NSU_RC_DIR "${CMAKE_CURRENT_BINARY_DIR}/winres")
        file(MAKE_DIRECTORY "${NSU_RC_DIR}")
        file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/app.manifest" NSU_MANIFEST)
        file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/packaging/assets/nsu.ico" NSU_ICON)
        configure_file(packaging/windows/app.rc.in "${NSU_RC_DIR}/app.rc" @ONLY)
        configure_file(packaging/windows/cli.rc.in "${NSU_RC_DIR}/cli.rc" @ONLY)
        list(APPEND NSU_GUI_SOURCES "${NSU_RC_DIR}/app.rc")
        target_sources(nsu PRIVATE "${NSU_RC_DIR}/cli.rc")
    endif()

    if(APPLE)
        add_executable(NSU-NetLogin MACOSX_BUNDLE ${NSU_GUI_SOURCES})
    elseif(WIN32)
        add_executable(NSU-NetLogin WIN32 ${NSU_GUI_SOURCES})
    else()
        add_executable(NSU-NetLogin ${NSU_GUI_SOURCES})
    endif()

    target_link_libraries(NSU-NetLogin PRIVATE nsu_core wx::core wx::base)
    if(WIN32)
        target_link_libraries(NSU-NetLogin PRIVATE dwmapi)
    elseif(UNIX AND NOT APPLE)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
        target_link_libraries(NSU-NetLogin PRIVATE PkgConfig::GTK3 ${CMAKE_DL_LIBS})
    endif()
    target_include_directories(NSU-NetLogin PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/core")
    if(MSVC)
        target_compile_options(NSU-NetLogin PRIVATE /utf-8 /W3)
    else()
        target_compile_options(NSU-NetLogin PRIVATE -Wall -Wextra)
    endif()

    if(APPLE)
        set(NSU_MAC_ICON "${CMAKE_CURRENT_SOURCE_DIR}/packaging/assets/NSU-NetLogin.icns")
        set_source_files_properties("${NSU_MAC_ICON}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
        target_sources(NSU-NetLogin PRIVATE "${NSU_MAC_ICON}")
        set_target_properties(NSU-NetLogin PROPERTIES
            OUTPUT_NAME "NSU-NetLogin"
            MACOSX_BUNDLE_BUNDLE_NAME "NSU-NetLogin"
            MACOSX_BUNDLE_GUI_IDENTIFIER "com.nsu.netlogin"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
            MACOSX_BUNDLE_ICON_FILE "NSU-NetLogin.icns"
            MACOSX_BUNDLE_COPYRIGHT "dabaizuihei"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in"
        )
    elseif(WIN32)
        set_target_properties(NSU-NetLogin PROPERTIES OUTPUT_NAME "NSU-NetLogin")
    endif()
endif()

if(MSVC)
    target_link_options(NSU-NetLogin PRIVATE /MANIFEST:NO)
    target_link_options(nsu PRIVATE /MANIFEST:NO)
endif()

# ---------------------------------------------------------------------------- tests

if(NSU_BUILD_TESTS)
    enable_testing()
    add_test(NAME cli_self_test COMMAND nsu self-test)
    add_test(NAME cli_version COMMAND nsu --version)
    set_tests_properties(cli_version PROPERTIES PASS_REGULAR_EXPRESSION "nsu ${PROJECT_VERSION}")
    add_test(NAME cli_help COMMAND nsu --help)
    set_tests_properties(cli_help PROPERTIES PASS_REGULAR_EXPRESSION "用法")
endif()
