# anyfileqt/app/CMakeLists.txt
set(CMAKE_AUTOMOC ON)

# Everything but main.cpp is a library so the test binary can link it and
# construct a real MainWindow. Q_OBJECT headers are listed as sources: AUTOMOC
# looks for the header beside the .cpp that includes it, and with headers
# included as "app/x.h" it would not find them otherwise.
add_library(anyfile_app STATIC
    settings.cpp        settings.h
    fsproxy.cpp         fsproxy.h
    filetypes.cpp       filetypes.h
    filepane.cpp        filepane.h
    navpane.cpp         navpane.h
    conflictdialog.cpp  conflictdialog.h
    opspanel.cpp        opspanel.h
    dropaction.cpp      dropaction.h
    mainwindow.cpp      mainwindow.h
    icons.cpp           icons.h
    propertiesdialog.cpp propertiesdialog.h
    platform/platform.cpp platform/platform.h
    platform/openwith.h
    platform/xdgapps.cpp  platform/xdgapps.h
    openwithdialog.cpp  openwithdialog.h
    aboutdialog.cpp  aboutdialog.h
)

# The license texts, compiled in for Help > About > Licenses (aboutdialog.h).
qt_add_resources(anyfile_app "legal"
    PREFIX "/legal"
    BASE "${PROJECT_SOURCE_DIR}"
    FILES
        "${PROJECT_SOURCE_DIR}/LICENSE"
        "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
        "${PROJECT_SOURCE_DIR}/licenses/LGPL-3.0.txt"
        "${PROJECT_SOURCE_DIR}/licenses/GPL-3.0.txt"
        "${PROJECT_SOURCE_DIR}/licenses/libarchive.txt"
        "${PROJECT_SOURCE_DIR}/licenses/zlib.txt"
        "${PROJECT_SOURCE_DIR}/licenses/bzip2.txt"
        "${PROJECT_SOURCE_DIR}/licenses/xz-liblzma-0BSD.txt"
        "${PROJECT_SOURCE_DIR}/licenses/zstd-BSD.txt")

# The icon at every size, for the window icon on Windows and Linux and for the
# About box everywhere (assets/make_icons.py draws them).
qt_add_resources(anyfile_app "appicon"
    PREFIX "/icons"
    BASE "${PROJECT_SOURCE_DIR}/assets"
    FILES
        "${PROJECT_SOURCE_DIR}/assets/anyfile-16.png"
        "${PROJECT_SOURCE_DIR}/assets/anyfile-24.png"
        "${PROJECT_SOURCE_DIR}/assets/anyfile-32.png"
        "${PROJECT_SOURCE_DIR}/assets/anyfile-48.png"
        "${PROJECT_SOURCE_DIR}/assets/anyfile-64.png"
        "${PROJECT_SOURCE_DIR}/assets/anyfile-128.png"
        "${PROJECT_SOURCE_DIR}/assets/anyfile-256.png"
        "${PROJECT_SOURCE_DIR}/assets/anyfile-512.png")

# Open with: one backend per platform (platform/openwith.h). xdgapps is built
# everywhere, so its tests run on every CI runner.
if(APPLE)
    target_sources(anyfile_app PRIVATE platform/openwith_mac.mm)
    target_link_libraries(anyfile_app PRIVATE "-framework AppKit" "-framework CoreServices")
elseif(WIN32)
    target_sources(anyfile_app PRIVATE platform/openwith_win.cpp)
    target_link_libraries(anyfile_app PRIVATE ole32 shlwapi uuid)
else()
    target_sources(anyfile_app PRIVATE platform/openwith_linux.cpp)
endif()
target_include_directories(anyfile_app PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>)
target_link_libraries(anyfile_app PUBLIC anyfile::core Qt6::Widgets Qt6::Gui)
# On the LIBRARY, not only the executable: the About box lives in the library,
# and a define scoped to the executable would leave it reporting a default.
target_compile_definitions(anyfile_app PUBLIC ANYFILE_VERSION="${PROJECT_VERSION}")

if(WIN32)
    # SHGetFileInfoW, for the Type column (filetypes.cpp).
    target_link_libraries(anyfile_app PRIVATE shell32)
endif()

if(MSVC)
    target_compile_options(anyfile_app PRIVATE /W4)
    target_compile_definitions(anyfile_app PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    target_compile_options(anyfile_app PRIVATE -Wall -Wextra)
endif()

set(ANYFILE_ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/../assets")

if(CMAKE_OSX_DEPLOYMENT_TARGET)
    set(ANYFILE_MIN_MACOS "${CMAKE_OSX_DEPLOYMENT_TARGET}")
else()
    set(ANYFILE_MIN_MACOS "11.0")
endif()

# Icons are optional until assets/ exists. Listed as sources when present, so
# a changed icon rebuilds; absent, the platform's generic icon is used.
set(ANYFILE_PLATFORM_SOURCES)
set(ANYFILE_ICNS_NAME "")
if(APPLE AND EXISTS "${ANYFILE_ASSETS}/anyfile.icns")
    list(APPEND ANYFILE_PLATFORM_SOURCES "${ANYFILE_ASSETS}/anyfile.icns")
    set_source_files_properties("${ANYFILE_ASSETS}/anyfile.icns" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources")
    set(ANYFILE_ICNS_NAME "anyfile.icns")
elseif(WIN32 AND EXISTS "${ANYFILE_ASSETS}/anyfile.ico")
    list(APPEND ANYFILE_PLATFORM_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/anyfile.rc")
endif()

add_executable(anyfile main.cpp ${ANYFILE_PLATFORM_SOURCES})
target_link_libraries(anyfile PRIVATE anyfile_app)

set_target_properties(anyfile PROPERTIES
    # /SUBSYSTEM:WINDOWS: no console window behind the app on Windows.
    # main.cpp reattaches stdout so --check still prints.
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME "AnyFile"
    MACOSX_BUNDLE_GUI_IDENTIFIER "org.anyfileqt.anyfile"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_ICON_FILE "${ANYFILE_ICNS_NAME}"
    MACOSX_BUNDLE_COPYRIGHT "Copyright (C) 2026 Scott Peterman. GPLv3."
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
    OUTPUT_NAME "anyfile"
)

if(ANYFILE_BUILD_TESTS)
    add_executable(anyfile_app_tests tests/test_app.cpp tests/test_openwith.cpp)
    target_link_libraries(anyfile_app_tests PRIVATE anyfile_app)
    target_include_directories(anyfile_app_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../core/tests)
    add_test(NAME anyfile_app COMMAND anyfile_app_tests)
    # A QApplication is constructed: the views need a real style.
    set_tests_properties(anyfile_app PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
