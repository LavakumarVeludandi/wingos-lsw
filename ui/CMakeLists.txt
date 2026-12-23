# lsw-ui: WingOS-LSW's screens made with Strata. Also builds on its own:
#   cmake -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/strata-sdk
cmake_minimum_required(VERSION 3.22)
project(lsw-ui VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.12 REQUIRED COMPONENTS Quick Network)
if(NOT TARGET Strata::Strata)
    find_package(Strata 0.1 REQUIRED)
endif()
qt_standard_project_setup(REQUIRES 6.12)

if(NOT QT_QML_OUTPUT_DIRECTORY)
    set(QT_QML_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml)
endif()

qt_add_executable(lsw-ui src/main.cpp)
set_source_files_properties(qml/Figures.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(../data/org.wingos.lsw.App.svg PROPERTIES QT_RESOURCE_ALIAS icon.svg)
qt_add_qml_module(lsw-ui
    URI WingOS.Lsw
    VERSION 1.0
    SOURCES src/lsw.h src/lsw.cpp
    QML_FILES
        qml/Main.qml
        qml/MachinesPage.qml
        qml/DashboardPage.qml
        qml/ProgramPage.qml
        qml/AppTile.qml
        qml/AppsPage.qml
        qml/SettingsPage.qml
        qml/AboutPage.qml
        qml/UpdatesPage.qml
        qml/LicencePage.qml
        qml/Popup.qml
        qml/SetupPage.qml
        qml/Figures.qml
        qml/figures.js
        qml/apps.js
    RESOURCES ../data/org.wingos.lsw.App.svg
)
target_include_directories(lsw-ui PRIVATE src)  # (for the generated QML registrations)
target_link_libraries(lsw-ui PRIVATE Qt6::Quick Qt6::Network Strata::Strata)
option(LSW_UI_TOUR "The screenshot tour (developers only; ui/src/tour.cpp)" OFF)
if(LSW_UI_TOUR)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    target_sources(lsw-ui PRIVATE src/tour.cpp)
    target_compile_definitions(lsw-ui PRIVATE LSW_UI_TOUR)
    target_link_libraries(lsw-ui PRIVATE Qt6::Test)
endif()
# Installed, it finds a Strata that is not in the system's folders (the rpm's own copy).
set_target_properties(lsw-ui PROPERTIES INSTALL_RPATH_USE_LINK_PATH ON)

include(GNUInstallDirs)
install(TARGETS lsw-ui RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/lsw)

enable_testing()
add_test(NAME lsw-ui_smoke COMMAND lsw-ui --smoke)
find_program(QMLTESTRUNNER qmltestrunner PATHS ${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS} /usr/lib64/qt6/bin)
if(QMLTESTRUNNER)
    add_test(NAME lsw-ui_figures COMMAND ${QMLTESTRUNNER} -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_figures.qml)
    set_tests_properties(lsw-ui_figures PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME lsw-ui_apps COMMAND ${QMLTESTRUNNER} -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_apps.qml)
    set_tests_properties(lsw-ui_apps PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(Strata_DIR) # (the tiles need Strata's QML: an installed SDK's, beside its CMake files)
        get_filename_component(strata_root "${Strata_DIR}/../../.." ABSOLUTE)
        add_test(NAME lsw-ui_apptile COMMAND ${QMLTESTRUNNER} -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_apptile.qml)
        set_tests_properties(lsw-ui_apptile PROPERTIES ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;QML_IMPORT_PATH=${strata_root}/lib64/qml;LD_LIBRARY_PATH=${strata_root}/lib64;WINGOS_SHELL_SERVICE=org.wingos.test.none")
    endif()
endif()
set_tests_properties(lsw-ui_smoke PROPERTIES
    ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1;QML_DISABLE_DISK_CACHE=1;QT_QPA_PLATFORM=offscreen;STRATA_DU_PX=4;WINGOS_SHELL_SERVICE=org.wingos.test.none;LSW_COMMAND=/bin/false")
