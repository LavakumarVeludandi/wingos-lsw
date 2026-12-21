# WingOS – Linux Subsystem for Windows: everything, for installing.
#   cmake -S . -B build && cmake --build build && sudo cmake --install build
cmake_minimum_required(VERSION 3.25)
project(wingos-lsw VERSION 0.1.0 LANGUAGES C CXX)
include(GNUInstallDirs)
enable_testing()

add_subdirectory(client)

# Cameras for Windows: FreeRDP's camera channel, which Fedora's FreeRDP
# lacks (needs libusb1-devel).
option(LSW_CAMERA "Build FreeRDP's camera channel for lsw-client" ON)
if(LSW_CAMERA)
    add_subdirectory(third_party/freerdp-rdpecam)
endif()

install(PROGRAMS cli/lsw cli/lsw-app DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/org.wingos.lsw.App.desktop data/lsw.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(DIRECTORY cli/lsw_app DESTINATION ${CMAKE_INSTALL_DATADIR}/lsw
    FILES_MATCHING PATTERN "*.py" PATTERN "*.svg" PATTERN "__pycache__" EXCLUDE)
install(FILES bridge/windows-setup.bat container/Containerfile DESTINATION ${CMAKE_INSTALL_DATADIR}/lsw)
install(FILES data/org.wingos.lsw.App.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

# lsw-bridge.exe, the helper lsw puts into Windows, needs MinGW-w64
# (Fedora: mingw64-gcc-c++ mingw64-winpthreads-static).
option(LSW_BRIDGE "Build lsw-bridge.exe for Windows" ON)
if(LSW_BRIDGE)
    find_program(MINGW_CXX x86_64-w64-mingw32-g++)
    if(MINGW_CXX)
        set(BRIDGE_EXE ${CMAKE_CURRENT_BINARY_DIR}/lsw-bridge.exe)
        add_custom_command(OUTPUT ${BRIDGE_EXE}
            COMMAND ${MINGW_CXX} -O2 -std=c++20 -Wall -Wextra -static -mwindows -s
                    -o ${BRIDGE_EXE} ${CMAKE_CURRENT_SOURCE_DIR}/bridge/lsw-bridge.cpp
                    -lwtsapi32 -lpsapi -lshell32 -ladvapi32 -lole32 -luuid -lgdi32 -luser32 -lws2_32 -lshlwapi -liphlpapi -lbcrypt -ldwmapi
            DEPENDS bridge/lsw-bridge.cpp
            COMMENT "Building lsw-bridge.exe for Windows")
        # lsw-capture.exe, beside it: windows' pictures for the fast lane (a test).
        set(CAPTURE_EXE ${CMAKE_CURRENT_BINARY_DIR}/lsw-capture.exe)
        add_custom_command(OUTPUT ${CAPTURE_EXE}
            COMMAND ${MINGW_CXX} -O2 -std=c++20 -Wall -Wextra -static -mwindows -s
                    -o ${CAPTURE_EXE} ${CMAKE_CURRENT_SOURCE_DIR}/bridge/lsw-capture.cpp -ldwmapi -ld3d11 -lruntimeobject
            DEPENDS bridge/lsw-capture.cpp
            COMMENT "Building lsw-capture.exe for Windows")
        add_custom_target(lsw-bridge ALL DEPENDS ${BRIDGE_EXE} ${CAPTURE_EXE})
        install(FILES ${BRIDGE_EXE} ${CAPTURE_EXE} DESTINATION ${CMAKE_INSTALL_DATADIR}/lsw)
    else()
        message(WARNING "x86_64-w64-mingw32-g++ not found: no lsw-bridge.exe, so no formatted copy and paste with Windows")
    endif()
endif()
