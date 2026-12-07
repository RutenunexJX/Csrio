cmake_minimum_required(VERSION 3.24)

project(
    Csrio
    VERSION 0.4.26
    DESCRIPTION "Csrio register-map editor for FPGA and SystemVerilog development"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(REGMAP_BUILD_APP "Build the Qt desktop application" ON)
option(REGMAP_BUILD_CLI "Build the regmapc command-line interface" ON)
option(REGMAP_BUILD_TESTS "Build unit tests" ON)
# Remove obsolete renderer choices from reconfigured build directories.
unset(REGMAP_UI_BACKEND CACHE)
unset(REGMAP_ENABLE_SUITEUI CACHE)
unset(REGMAP_ENABLE_ELA CACHE)
unset(SuiteUi_DIR CACHE)

if(WIN32 AND REGMAP_BUILD_APP)
    set(CMAKE_INSTALL_BINDIR "." CACHE STRING "Runtime installation directory" FORCE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(RegMapWarnings)

set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui GuiPrivate)
find_package(SuiteApp 1 CONFIG QUIET)
if(REGMAP_BUILD_APP)
    # ElaTabBar uses Qt private APIs; this revision is validated with Qt 6.10.2.
    find_package(Qt6 6.10.2 EXACT REQUIRED COMPONENTS Widgets WidgetsPrivate Concurrent)
    set(ELAWIDGETTOOLS_BUILD_STATIC_LIB OFF CACHE BOOL "Use the Ela DLL" FORCE)
    add_subdirectory(thirdparty/elawidgettools EXCLUDE_FROM_ALL)
    set_target_properties(ElaWidgetTools PROPERTIES AUTOMOC ON AUTORCC ON)
endif()
include(RegMapDependencies)

add_subdirectory(src/core)

if(REGMAP_BUILD_CLI)
    add_subdirectory(src/cli)
endif()

if(REGMAP_BUILD_APP)
    add_subdirectory(src/app)
endif()

if(REGMAP_BUILD_TESTS)
    include(CTest)
    enable_testing()
    add_subdirectory(tests)
endif()

# Every executable using the core API locates the same renderer next to itself.
# This also stages resources for selective target builds and multi-config builds.
set(_xlsx_consumers)
get_property(_xlsx_directories DIRECTORY PROPERTY SUBDIRECTORIES)
foreach(_directory IN ITEMS src/cli src/app tests)
    if("${PROJECT_SOURCE_DIR}/${_directory}" IN_LIST _xlsx_directories)
        get_property(_targets DIRECTORY "${_directory}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach(_target IN LISTS _targets)
            get_target_property(_type ${_target} TYPE)
            if(_type STREQUAL "EXECUTABLE")
                list(APPEND _xlsx_consumers ${_target})
            endif()
        endforeach()
    endif()
endforeach()
add_custom_target(regmap_xlsx_runtime DEPENDS regmap_xlsx_renderer)
foreach(_target IN LISTS _xlsx_consumers)
    add_dependencies(${_target} regmap_xlsx_runtime)
    add_custom_command(TARGET regmap_xlsx_runtime POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${_target}>/resources/xlsx"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:regmap_xlsx_renderer> "$<TARGET_FILE_DIR:${_target}>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${PROJECT_SOURCE_DIR}/thirdparty/noto-sans-sc/NotoSansSC.ttf"
            "${PROJECT_SOURCE_DIR}/thirdparty/noto-sans-sc/OFL.txt"
            "$<TARGET_FILE_DIR:${_target}>/resources/xlsx")
endforeach()

if(WIN32 AND REGMAP_BUILD_APP)
    include(RegMapPackaging)
endif()
