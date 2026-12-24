# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
cmake_minimum_required(VERSION 3.25)
project(orangesync VERSION 2.0.3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Network Concurrent DBus)
find_package(Qt6Keychain REQUIRED)
qt_standard_project_setup()

# QtKeychain exports different target names depending on the distribution / version.
if(TARGET Qt6Keychain::Qt6Keychain)
    set(ORANGESYNC_KEYCHAIN_TARGET Qt6Keychain::Qt6Keychain)
elseif(TARGET qt6keychain)
    set(ORANGESYNC_KEYCHAIN_TARGET qt6keychain)
else()
    message(FATAL_ERROR "QtKeychain was found but exports no known CMake target")
endif()

# Everything that is not user interface: the engine, the scheduler and the D-Bus plumbing. Used by the window,
# the background service and the tests.
qt_add_library(orangesync_core STATIC
    app/util.hpp
    app/i18n.hpp
    app/i18n.cpp
    app/profile.hpp
    app/profile.cpp
    app/ignorematcher.hpp
    app/ignorematcher.cpp
    app/mountinfo.hpp
    app/mountinfo.cpp
    app/netutil.hpp
    app/netutil.cpp
    app/syncengine.hpp
    app/syncengine.cpp
    app/rsyncparse.hpp
    app/rsyncparse.cpp
    app/rsyncbackend.cpp
    app/conditions.hpp
    app/conditions.cpp
    app/notifier.hpp
    app/notifier.cpp
    app/ipc.hpp
    app/ipc.cpp
    app/history.hpp
    app/history.cpp
    app/credentials.hpp
    app/credentials.cpp
    app/giomount.hpp
    app/giomount.cpp
    app/smburl.hpp
    app/smburl.cpp
    app/controller.hpp
    app/controller.cpp
    app/syncmanager.hpp
    app/syncmanager.cpp
    app/wire.hpp
    app/wire.cpp
    app/dbusservice.hpp
    app/dbusservice.cpp
    app/remotecontroller.hpp
    app/remotecontroller.cpp
)
target_include_directories(orangesync_core PUBLIC app)
target_link_libraries(orangesync_core PUBLIC
    Qt6::Core
    Qt6::Network
    Qt6::Concurrent
    Qt6::DBus
    ${ORANGESYNC_KEYCHAIN_TARGET}
)
target_compile_definitions(orangesync_core PUBLIC
    PROJECT_VERSION="${PROJECT_VERSION}"
    QT_NO_FOREACH
)
target_compile_options(orangesync_core PRIVATE -Wall -Wextra -Wpedantic)

qt_add_executable(orangesync
    app/main.cpp
    app/widgets.hpp
    app/widgets.cpp
    app/smbbrowse.hpp
    app/smbbrowse.cpp
    app/profiledialog.hpp
    app/profiledialog.cpp
    app/pages.hpp
    app/dashboardpage.cpp
    app/profilespage.cpp
    app/previewpage.cpp
    app/logpage.cpp
    app/historypage.cpp
    app/settingspage.cpp
    app/aboutpage.cpp
    app/wizard.hpp
    app/wizard.cpp
    app/mainwindow.hpp
    app/mainwindow.cpp
)

# Embed the application icon so the executable is fully self-contained.
set_source_files_properties(data/orangesync.svg PROPERTIES QT_RESOURCE_ALIAS orangesync.svg)
qt_add_resources(orangesync "app_resources"
    PREFIX "/icons"
    FILES data/orangesync.svg
)
target_link_libraries(orangesync PRIVATE orangesync_core Qt6::Gui Qt6::Widgets)
target_compile_options(orangesync PRIVATE -Wall -Wextra -Wpedantic)

qt_add_executable(orangesyncd app/daemon_main.cpp)
target_link_libraries(orangesyncd PRIVATE orangesync_core)
target_compile_options(orangesyncd PRIVATE -Wall -Wextra -Wpedantic)

include(GNUInstallDirs)
install(TARGETS orangesync orangesyncd RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/orangesync.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/orangesync.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
# Dolphin context menu (Plasma 6 reads service menus from kio/servicemenus) and AppStream metadata.
install(FILES data/orangesync-servicemenu.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/kio/servicemenus)
install(FILES data/orangesync.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)

# Background service: D-Bus activation hands over to the systemd user unit.
set(ORANGESYNC_DAEMON_PATH "${CMAKE_INSTALL_FULL_BINDIR}/orangesyncd")
configure_file(data/org.orangesync.Daemon.service.in org.orangesync.Daemon.service @ONLY)
configure_file(data/orangesyncd.service.in orangesyncd.service @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/org.orangesync.Daemon.service
        DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/services)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/orangesyncd.service DESTINATION lib/systemd/user)

# Integration tests (run with: cmake -B build -DORANGESYNC_BUILD_TESTS=ON && ctest --test-dir build)
option(ORANGESYNC_BUILD_TESTS "Build the tests" OFF)
if(ORANGESYNC_BUILD_TESTS)
    enable_testing()
    foreach(name engine rsync conditions plasma daemon smb)
        qt_add_executable(${name}_test tests/${name}_test.cpp)
        target_link_libraries(${name}_test PRIVATE orangesync_core)
        target_compile_options(${name}_test PRIVATE -Wall -Wextra)
    endforeach()
    add_test(NAME engine COMMAND engine_test)
    add_test(NAME rsync COMMAND rsync_test)
    add_test(NAME conditions COMMAND conditions_test)
    add_test(NAME plasma COMMAND plasma_test)
    add_test(NAME smb COMMAND smb_test) # address handling; see tests/smb_test.cpp for the server tests
    # Runs the real service on a private message bus.
    find_program(DBUS_RUN_SESSION dbus-run-session)
    if(DBUS_RUN_SESSION)
        add_test(NAME daemon COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:daemon_test> $<TARGET_FILE:orangesyncd>)
    endif()
endif()
