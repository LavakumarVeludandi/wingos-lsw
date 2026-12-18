# FreeRDP 3.34.2's camera channel (MS-RDPECAM, Apache-2.0), unchanged, built
# as plugins for a FreeRDP built without it (Fedora's). lsw-client loads
# them from libexec/lsw/freerdp.
find_package(PkgConfig REQUIRED)
pkg_check_modules(RDPECAM REQUIRED IMPORTED_TARGET freerdp3 freerdp-client3 winpr3 libusb-1.0)
add_library(rdpecam-client MODULE camera_device_enum_main.c camera_device_main.c encoding.c)
add_library(rdpecam-client-v4l MODULE v4l/camera_v4l.c v4l/uvc_h264.c encoding.c)
# The names FreeRDP's loader looks for in a dynamic plugin.
target_compile_definitions(rdpecam-client PRIVATE rdpecam_DVCPluginEntry=DVCPluginEntry)
target_compile_definitions(rdpecam-client-v4l PRIVATE v4l_freerdp_rdpecam_client_subsystem_entry=freerdp_rdpecam_client_subsystem_entry)
foreach(t rdpecam-client rdpecam-client-v4l)
    target_compile_definitions(${t} PRIVATE WITH_V4L CHANNEL_RDPECAM_CLIENT)
    target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${t} PRIVATE PkgConfig::RDPECAM)
    set_target_properties(${t} PROPERTIES PREFIX "lib" LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/client/freerdp)
    install(TARGETS ${t} LIBRARY DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/lsw/freerdp)
endforeach()
