cmake_minimum_required(VERSION 3.25)
project(orangesync VERSION 1.0.6 LANGUAGES CXX)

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

qt_add_executable(orangesync
    app/main.cpp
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
    app/syncmanager.hpp
    app/syncmanager.cpp
    app/widgets.hpp
    app/widgets.cpp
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

target_link_libraries(orangesync PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::Concurrent
    Qt6::DBus
    ${ORANGESYNC_KEYCHAIN_TARGET}
)

target_compile_definitions(orangesync PRIVATE
    PROJECT_VERSION="${PROJECT_VERSION}"
    QT_NO_FOREACH
)

target_compile_options(orangesync PRIVATE -Wall -Wextra -Wpedantic)

include(GNUInstallDirs)
install(TARGETS orangesync RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/orangesync.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/orangesync.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
# Dolphin context menu (Plasma 6 reads service menus from kio/servicemenus) and AppStream metadata.
install(FILES data/orangesync-servicemenu.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/kio/servicemenus)
install(FILES data/orangesync.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)

# Engine integration tests (run with: cmake -B build -DORANGESYNC_BUILD_TESTS=ON && ctest --test-dir build)
option(ORANGESYNC_BUILD_TESTS "Build the synchronization engine tests" OFF)
if(ORANGESYNC_BUILD_TESTS)
    enable_testing()
    qt_add_executable(engine_test
        tests/engine_test.cpp
        app/syncengine.cpp
        app/rsyncparse.cpp
        app/rsyncbackend.cpp
        app/profile.cpp
        app/ignorematcher.cpp
        app/mountinfo.cpp
        app/i18n.cpp
    )
    target_include_directories(engine_test PRIVATE app)
    target_link_libraries(engine_test PRIVATE Qt6::Core)
    target_compile_options(engine_test PRIVATE -Wall -Wextra)
    add_test(NAME engine COMMAND engine_test)

    qt_add_executable(rsync_test
        tests/rsync_test.cpp
        app/syncengine.cpp
        app/rsyncparse.cpp
        app/rsyncbackend.cpp
        app/profile.cpp
        app/ignorematcher.cpp
        app/mountinfo.cpp
        app/i18n.cpp
    )
    target_include_directories(rsync_test PRIVATE app)
    target_link_libraries(rsync_test PRIVATE Qt6::Core)
    target_compile_options(rsync_test PRIVATE -Wall -Wextra)
    add_test(NAME rsync COMMAND rsync_test)

    qt_add_executable(conditions_test
        tests/conditions_test.cpp
        app/conditions.cpp
        app/profile.cpp
        app/mountinfo.cpp
        app/i18n.cpp
    )
    target_include_directories(conditions_test PRIVATE app)
    target_link_libraries(conditions_test PRIVATE Qt6::Core Qt6::Network)
    target_compile_options(conditions_test PRIVATE -Wall -Wextra)
    add_test(NAME conditions COMMAND conditions_test)

    qt_add_executable(plasma_test
        tests/plasma_test.cpp
        app/history.cpp
        app/ipc.cpp
        app/notifier.hpp
        app/notifier.cpp
        app/syncmanager.hpp
        app/syncmanager.cpp
        app/syncengine.cpp
        app/rsyncparse.cpp
        app/rsyncbackend.cpp
        app/conditions.hpp
        app/conditions.cpp
        app/credentials.hpp
        app/credentials.cpp
        app/giomount.hpp
        app/giomount.cpp
        app/netutil.cpp
        app/profile.cpp
        app/ignorematcher.cpp
        app/mountinfo.cpp
        app/i18n.cpp
    )
    target_include_directories(plasma_test PRIVATE app)
    target_link_libraries(plasma_test PRIVATE Qt6::Core Qt6::Network Qt6::Concurrent Qt6::DBus ${ORANGESYNC_KEYCHAIN_TARGET})
    target_compile_definitions(plasma_test PRIVATE PROJECT_VERSION="${PROJECT_VERSION}")
    target_compile_options(plasma_test PRIVATE -Wall -Wextra)
    add_test(NAME plasma COMMAND plasma_test)
endif()
