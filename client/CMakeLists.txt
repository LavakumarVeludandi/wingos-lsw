cmake_minimum_required(VERSION 3.25)
project(lsw-client VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(GNUInstallDirs)

# Qt6::GuiPrivate only for QPlatformNativeInterface: the xdg_toplevel behind a
# window, which Qt offers no public way to reach.
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui GuiPrivate DBus)
include(engine.cmake)
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(CRYPTO REQUIRED IMPORTED_TARGET libcrypto>=3)
pkg_get_variable(WAYLAND_PROTOCOLS wayland-protocols pkgdatadir)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

# Client code for the protocols wayland.cpp speaks to the compositor.
set(PROTOCOLS
    ${WAYLAND_PROTOCOLS}/stable/xdg-shell/xdg-shell.xml
    ${WAYLAND_PROTOCOLS}/staging/xdg-toplevel-icon/xdg-toplevel-icon-v1.xml)
set(PROTOCOL_SOURCES)
foreach(xml ${PROTOCOLS})
    get_filename_component(name ${xml} NAME_WE)
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${name}-client-protocol.h ${CMAKE_CURRENT_BINARY_DIR}/${name}-protocol.c
        COMMAND ${WAYLAND_SCANNER} client-header ${xml} ${CMAKE_CURRENT_BINARY_DIR}/${name}-client-protocol.h
        COMMAND ${WAYLAND_SCANNER} private-code ${xml} ${CMAKE_CURRENT_BINARY_DIR}/${name}-protocol.c
        DEPENDS ${xml})
    list(APPEND PROTOCOL_SOURCES ${CMAKE_CURRENT_BINARY_DIR}/${name}-client-protocol.h ${CMAKE_CURRENT_BINARY_DIR}/${name}-protocol.c)
endforeach()

qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(lsw-client
    src/main.cpp
    src/railwindow.cpp src/railwindow.h src/edges.h
    src/desktopwindow.cpp src/desktopwindow.h
    src/rail.cpp src/rail.h
    src/loading.cpp src/loading.h
    src/style.cpp src/style.h
    src/pointer.cpp src/pointer.h
    src/service.cpp src/service.h
    src/tray.cpp src/tray.h src/trayitem.cpp src/trayitem.h
    src/machinemenu.cpp src/machinemenu.h
    src/selftest.cpp src/selftest.h
    src/wayland.cpp src/wayland.h
    src/screens.cpp src/screens.h
    src/disks.cpp src/disks.h
    src/lane.cpp src/lane.h src/lanecipher.h src/lanefiles.cpp src/lanefiles.h
    ${PROTOCOL_SOURCES}
)
target_include_directories(lsw-client PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(lsw-client PRIVATE LSW_CLIENT_VERSION="${PROJECT_VERSION}")

target_link_libraries(lsw-client PRIVATE
    Qt6::Gui Qt6::GuiPrivate Qt6::DBus
    lsw-engine PkgConfig::WAYLAND PkgConfig::CRYPTO
)

install(TARGETS lsw-client RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/lsw)

# How Windows' monitors are laid out for this desktop's screens; needs no display.
option(BUILD_TESTING "Build the tests" ON)
if(BUILD_TESTING)
    enable_testing()
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
    qt_add_executable(monitors-test tests/monitors-test.cpp)
    target_link_libraries(monitors-test PRIVATE Qt6::Test lsw-engine)
    add_test(NAME monitors COMMAND monitors-test)
    # The list of copied files as Windows gets it.
    qt_add_executable(clipboard-test tests/clipboard-test.cpp)
    target_link_libraries(clipboard-test PRIVATE Qt6::Test lsw-engine)
    add_test(NAME clipboard COMMAND clipboard-test)
    # The apps in lsw's tray menu.
    qt_add_executable(menu-test tests/menu-test.cpp src/machinemenu.cpp src/machinemenu.h src/trayitem.cpp src/trayitem.h)
    target_link_libraries(menu-test PRIVATE Qt6::Test Qt6::DBus lsw-engine)
    add_test(NAME menu COMMAND menu-test)
    qt_add_executable(bridge-test tests/bridge-test.cpp src/bridgeproto.h)
    target_link_libraries(bridge-test PRIVATE Qt6::Test)
    add_test(NAME bridge COMMAND bridge-test)
    qt_add_executable(pointer-test tests/pointer-test.cpp src/pointer.cpp src/pointer.h src/bridgeproto.h)
    target_include_directories(pointer-test PRIVATE src)
    target_link_libraries(pointer-test PRIVATE Qt6::Test Qt6::Gui)
    add_test(NAME pointer COMMAND pointer-test)
    qt_add_executable(edges-test tests/edges-test.cpp src/edges.h)
    target_include_directories(edges-test PRIVATE src)
    target_link_libraries(edges-test PRIVATE Qt6::Test Qt6::Gui)
    add_test(NAME edges COMMAND edges-test)
    # What the fast lane's encryption lets through.
    qt_add_executable(lane-test tests/lane-test.cpp src/lanecipher.h)
    target_include_directories(lane-test PRIVATE src)
    target_link_libraries(lane-test PRIVATE Qt6::Test PkgConfig::CRYPTO)
    add_test(NAME lane COMMAND lane-test)
    qt_add_executable(lanefiles-test tests/lanefiles-test.cpp src/lanefiles.cpp src/lanefiles.h)
    target_include_directories(lanefiles-test PRIVATE src)
    target_link_libraries(lanefiles-test PRIVATE Qt6::Test)
    add_test(NAME lanefiles COMMAND lanefiles-test)
endif()
