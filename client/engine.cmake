# The Remote Desktop engine: the FreeRDP connection and its graphics
# pipeline, clipboard, sound and drives, reconnecting, keyboard layout and
# input, and the whole-desktop session. Adds the static library lsw-engine,
# with its headers on the include path.

set(LSW_ENGINE_DIR ${CMAKE_CURRENT_LIST_DIR})

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network)
find_package(PkgConfig REQUIRED)
# 3.32 is the first FreeRDP that drew RemoteApp windows properly on Wild OS
# hardware; 3.15 drew only the first frame of each window.
pkg_check_modules(FREERDP REQUIRED IMPORTED_TARGET freerdp3>=3.32 freerdp-client3>=3.32 winpr3>=3.32)

add_library(lsw-engine STATIC
    ${LSW_ENGINE_DIR}/src/client.cpp ${LSW_ENGINE_DIR}/src/client.h
    ${LSW_ENGINE_DIR}/src/bridge.cpp ${LSW_ENGINE_DIR}/src/bridge.h ${LSW_ENGINE_DIR}/src/bridgeproto.h
    ${LSW_ENGINE_DIR}/src/clipboard.cpp ${LSW_ENGINE_DIR}/src/clipboard.h
    ${LSW_ENGINE_DIR}/src/lanefiles.cpp ${LSW_ENGINE_DIR}/src/lanefiles.h
    ${LSW_ENGINE_DIR}/src/keymap.cpp ${LSW_ENGINE_DIR}/src/keymap.h
    ${LSW_ENGINE_DIR}/src/input.cpp ${LSW_ENGINE_DIR}/src/input.h
    ${LSW_ENGINE_DIR}/src/desktop.cpp ${LSW_ENGINE_DIR}/src/desktop.h
    ${LSW_ENGINE_DIR}/src/monitors.cpp ${LSW_ENGINE_DIR}/src/monitors.h
)
set_target_properties(lsw-engine PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(lsw-engine PUBLIC ${LSW_ENGINE_DIR}/src)
# Nothing here may lean on API FreeRDP has already marked for removal.
target_compile_definitions(lsw-engine PUBLIC WITHOUT_FREERDP_3x_DEPRECATED)
target_link_libraries(lsw-engine PUBLIC Qt6::Gui Qt6::Network PkgConfig::FREERDP)
