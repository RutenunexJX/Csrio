find_package(Qt6 6.5 REQUIRED COMPONENTS Test)
get_filename_component(
    REGMAP_TEST_TOOLCHAIN_RUNTIME_DIR
    "${CMAKE_CXX_COMPILER}"
    DIRECTORY
)

qt_add_executable(regmap_core_tests core_tests.cpp)
set_target_properties(regmap_core_tests PROPERTIES AUTOMOC ON)
target_link_libraries(
    regmap_core_tests
    PRIVATE
        RegMap::Core
        Qt6::Test
        ${REGMAP_XLSX_TARGET}
)
target_compile_features(regmap_core_tests PRIVATE cxx_std_20)
target_compile_definitions(
    regmap_core_tests
    PRIVATE
        REGMAP_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)
regmap_enable_warnings(regmap_core_tests)

qt_add_executable(regmap_workspace_performance workspace_performance.cpp)
target_link_libraries(regmap_workspace_performance PRIVATE RegMap::Core)
if(WIN32)
    target_link_libraries(regmap_workspace_performance PRIVATE psapi)
endif()
regmap_enable_warnings(regmap_workspace_performance)

add_test(NAME regmap_core_tests COMMAND regmap_core_tests -v1
    -o "${CMAKE_CURRENT_BINARY_DIR}/regmap_core_tests.log,txt" -o -,txt)
set_tests_properties(
    regmap_core_tests
    PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
)

if(TARGET RegMap::Cli)
    qt_add_executable(
        regmap_cli_tests
        cli_tests.cpp
    )
    set_target_properties(
        regmap_cli_tests
        PROPERTIES
            AUTOMOC ON
    )
    target_link_libraries(
        regmap_cli_tests
        PRIVATE
            RegMap::Cli
            Qt6::Test
    )
    target_compile_features(
        regmap_cli_tests
        PRIVATE
            cxx_std_20
    )
    if(TARGET regmapc)
        add_dependencies(
            regmap_cli_tests
            regmapc
        )
        target_compile_definitions(
            regmap_cli_tests
            PRIVATE
                REGMAP_CLI_EXECUTABLE="$<TARGET_FILE:regmapc>"
                REGMAP_TEST_QT_RUNTIME_DIR="$<TARGET_FILE_DIR:Qt6::Core>"
                REGMAP_TEST_TOOLCHAIN_RUNTIME_DIR="${REGMAP_TEST_TOOLCHAIN_RUNTIME_DIR}"
        )
    endif()
    regmap_enable_warnings(
        regmap_cli_tests)
    add_test(
        NAME regmap_cli_tests
        COMMAND regmap_cli_tests -v1 -o "${CMAKE_CURRENT_BINARY_DIR}/regmap_cli_tests.log,txt" -o -,txt
    )
    set_tests_properties(
        regmap_cli_tests
        PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )
endif()

if(TARGET RegMap::WorkbenchUi)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets)
    if(WIN32)
        find_package(Qt6 6.5 REQUIRED COMPONENTS Network)
        qt_add_executable(regmap_deskgrid_tests deskgrid_session_tests.cpp)
        set_target_properties(regmap_deskgrid_tests PROPERTIES AUTOMOC ON WIN32_EXECUTABLE OFF)
        target_link_libraries(regmap_deskgrid_tests PRIVATE RegMap::Core Qt6::Test Qt6::Widgets Qt6::Network user32 version)
        target_compile_definitions(regmap_deskgrid_tests PRIVATE
            REGMAP_GUI_EXECUTABLE="$<TARGET_FILE:regmap_workbench>"
            REGMAP_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
        add_dependencies(regmap_deskgrid_tests regmap_workbench)
        if(SuiteApp_FOUND AND TARGET regmapc)
            target_compile_definitions(regmap_deskgrid_tests PRIVATE REGMAP_CLI_EXECUTABLE="$<TARGET_FILE:regmapc>")
            add_dependencies(regmap_deskgrid_tests regmapc)
        endif()
        regmap_enable_warnings(regmap_deskgrid_tests)
        add_test(NAME regmap_deskgrid_native COMMAND regmap_deskgrid_tests -v1 -o "${CMAKE_CURRENT_BINARY_DIR}/deskgrid_session.log,txt" -o -,txt)
        set_tests_properties(regmap_deskgrid_native PROPERTIES RUN_SERIAL TRUE TIMEOUT 150
            ENVIRONMENT "QT_QPA_PLATFORM=windows"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>;PATH=path_list_prepend:${REGMAP_TEST_TOOLCHAIN_RUNTIME_DIR}")
    endif()
    qt_add_executable(regmap_identity_tests identity_tests.cpp)
    set_target_properties(regmap_identity_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(regmap_identity_tests PRIVATE RegMap::WorkbenchUi Qt6::Test)
    regmap_enable_warnings(regmap_identity_tests)
    add_test(NAME regmap_identity_tests COMMAND regmap_identity_tests)
    set_tests_properties(regmap_identity_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    qt_add_executable(regmap_usability_tests usability_tests.cpp)
    foreach(handbook_test IN ITEMS handbook_tests handbook_fields_tests)
        qt_add_executable(regmap_${handbook_test} ${handbook_test}.cpp)
        set_target_properties(regmap_${handbook_test} PROPERTIES AUTOMOC ON)
        target_link_libraries(regmap_${handbook_test} PRIVATE RegMap::WorkbenchUi Qt6::Test)
        regmap_enable_warnings(regmap_${handbook_test})
        add_test(NAME regmap_${handbook_test} COMMAND regmap_${handbook_test}
            -o "${CMAKE_CURRENT_BINARY_DIR}/regmap_${handbook_test}.log,txt" -o -,txt)
        set_tests_properties(regmap_${handbook_test} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endforeach()
    set_target_properties(regmap_usability_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(regmap_usability_tests PRIVATE RegMap::WorkbenchUi Qt6::Test)
    regmap_enable_warnings(regmap_usability_tests)
    add_test(NAME regmap_usability_tests COMMAND regmap_usability_tests)
    set_tests_properties(regmap_usability_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    qt_add_executable(regmap_gui_tests gui_smoke_tests.cpp)
    set_target_properties(regmap_gui_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(
        regmap_gui_tests
        PRIVATE
            RegMap::WorkbenchUi
            Qt6::Test
            ${REGMAP_XLSX_TARGET}
    )
    if(TARGET RegMap::Cli)
        target_link_libraries(
            regmap_gui_tests
            PRIVATE
                RegMap::Cli
        )
        target_compile_definitions(
            regmap_gui_tests
            PRIVATE
                REGMAP_GUI_TEST_HAS_CLI=1
        )
    endif()
    if(SuiteApp_FOUND)
        target_link_libraries(
            regmap_gui_tests
            PRIVATE SuiteApp::suiteapp
        )
        target_compile_definitions(
            regmap_gui_tests
            PRIVATE REGMAP_GUI_TEST_HAS_SUITEAPP=1
        )
    endif()
    if(TARGET regmap_workbench)
        add_dependencies(
            regmap_gui_tests
            regmap_workbench
        )
        target_compile_definitions(
            regmap_gui_tests
            PRIVATE
                REGMAP_WORKBENCH_EXECUTABLE="$<TARGET_FILE:regmap_workbench>"
                REGMAP_TEST_TOOLCHAIN_RUNTIME_DIR="${REGMAP_TEST_TOOLCHAIN_RUNTIME_DIR}"
        )
    endif()
    target_compile_features(regmap_gui_tests PRIVATE cxx_std_20)
    target_compile_definitions(regmap_gui_tests PRIVATE
        REGMAP_TEST_UI_INITIALIZATION REGMAP_EXPECTED_VERSION="${PROJECT_VERSION}")
    regmap_enable_warnings(regmap_gui_tests)
    add_test(
        NAME regmap_gui_tests
        COMMAND regmap_gui_tests -v1
            -o "${CMAKE_CURRENT_BINARY_DIR}/regmap_gui_tests.log,txt" -o -,txt
    )
    set_tests_properties(
        regmap_gui_tests
        PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )

    qt_add_executable(
        regmap_ui_snapshot
        ui_snapshot.cpp
    )
    set_target_properties(
        regmap_ui_snapshot
        PROPERTIES AUTOMOC ON
    )
    target_link_libraries(
        regmap_ui_snapshot
        PRIVATE
            RegMap::WorkbenchUi
            Qt6::Widgets
            ${REGMAP_XLSX_TARGET}
    )
    target_compile_features(
        regmap_ui_snapshot
        PRIVATE cxx_std_20
    )
    regmap_enable_warnings(regmap_ui_snapshot)

    if(SuiteApp_FOUND AND TARGET regmapc)
        qt_add_executable(regmap_cli_session_tests cli_session_tests.cpp)
        set_target_properties(regmap_cli_session_tests PROPERTIES AUTOMOC ON)
        target_link_libraries(regmap_cli_session_tests PRIVATE RegMap::WorkbenchUi SuiteApp::suiteapp Qt6::Test)
        target_compile_definitions(regmap_cli_session_tests PRIVATE
            REGMAP_CLI_EXECUTABLE="$<TARGET_FILE:regmapc>"
            REGMAP_GUI_EXECUTABLE="$<TARGET_FILE:regmap_workbench>")
        add_dependencies(regmap_cli_session_tests regmapc regmap_workbench)
        regmap_enable_warnings(regmap_cli_session_tests)
        add_test(NAME regmap_cli_session_tests COMMAND regmap_cli_session_tests
            -o "${CMAKE_CURRENT_BINARY_DIR}/regmap_cli_session_tests.log,txt")
        set_tests_properties(regmap_cli_session_tests PROPERTIES TIMEOUT 90
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
    if(SuiteApp_FOUND)
        qt_add_executable(
            regmap_suiteapp_integration_test
            suiteapp_integration_test.cpp
        )
        set_target_properties(
            regmap_suiteapp_integration_test
            PROPERTIES AUTOMOC ON
        )
        target_link_libraries(
            regmap_suiteapp_integration_test
            PRIVATE
                RegMap::WorkbenchUi
                SuiteApp::suiteapp
                Qt6::Test
        )
        target_compile_features(
            regmap_suiteapp_integration_test
            PRIVATE cxx_std_20
        )
        regmap_enable_warnings(regmap_suiteapp_integration_test)
        qt_add_executable(regmap_suiteapp_runtime_test suiteapp_runtime_test.cpp)
        set_target_properties(regmap_suiteapp_runtime_test PROPERTIES AUTOMOC ON)
        target_link_libraries(regmap_suiteapp_runtime_test PRIVATE
            RegMap::WorkbenchUi SuiteApp::suiteapp Qt6::Test)
        target_compile_definitions(regmap_suiteapp_runtime_test PRIVATE
            REGMAP_EXPECTED_VERSION="${PROJECT_VERSION}"
            REGMAP_SUITE_RUNTIME_EXECUTABLE="$<TARGET_FILE:SuiteApp::suite-runtime>")
        regmap_enable_warnings(regmap_suiteapp_runtime_test)
        add_test(NAME regmap_suiteapp_runtime_test COMMAND regmap_suiteapp_runtime_test
            -o "${CMAKE_CURRENT_BINARY_DIR}/regmap_suiteapp_runtime_test.log,txt")
        set_tests_properties(regmap_suiteapp_runtime_test PROPERTIES
            TIMEOUT 90
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
        add_test(
            NAME regmap_suiteapp_integration_test
            COMMAND regmap_suiteapp_integration_test
        )
        set_tests_properties(
            regmap_suiteapp_integration_test
            PROPERTIES
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
                ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
        )
    endif()
endif()

foreach(target regmap_gui_tests regmap_core_tests regmap_cli_tests regmap_suiteapp_integration_test)
    if(TARGET ${target})
        target_sources(${target} PRIVATE test_profile.cpp)
    endif()
endforeach()
if(REGMAP_BUILD_APP)
    qt_add_executable(regmap_ela_workbench_tests ela_workbench_test.cpp)
    set_target_properties(regmap_ela_workbench_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(regmap_ela_workbench_tests PRIVATE RegMap::WorkbenchUi Qt6::Test)
    add_test(NAME regmap_ela_workbench COMMAND regmap_ela_workbench_tests
        -o "${CMAKE_CURRENT_BINARY_DIR}/regmap_ela_workbench.log,txt")
    set_tests_properties(regmap_ela_workbench PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")

    qt_add_executable(regmap_ela_native_tests ela_native_capabilities_test.cpp test_profile.cpp)
    set_target_properties(regmap_ela_native_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(regmap_ela_native_tests PRIVATE RegMap::WorkbenchUi Qt6::Test Ela::WidgetTools)
    foreach(scale 1 2)
        add_test(NAME regmap_ela_native_${scale} COMMAND regmap_ela_native_tests
            -o "${CMAKE_CURRENT_BINARY_DIR}/regmap_ela_native_${scale}.log,txt")
        set_tests_properties(regmap_ela_native_${scale} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=${scale};QT_FONT_DPI=96;QT_SCREEN_SCALE_FACTORS=1"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endforeach()
    qt_add_executable(regmap_ui_performance ui_performance.cpp)
    set_target_properties(regmap_ui_performance PROPERTIES AUTOMOC ON)
    target_link_libraries(regmap_ui_performance PRIVATE RegMap::WorkbenchUi Qt6::Test)
    qt_add_executable(regmap_ela_remaining_tests ela_remaining_controls_test.cpp)
    set_target_properties(regmap_ela_remaining_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(regmap_ela_remaining_tests PRIVATE RegMap::WorkbenchUi Qt6::Test)
    add_test(NAME regmap_ela_remaining COMMAND regmap_ela_remaining_tests
        -o "${CMAKE_CURRENT_BINARY_DIR}/regmap_ela_remaining.log,txt")
    set_tests_properties(regmap_ela_remaining PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    qt_add_executable(regmap_ela_control_tests ela_controls_test.cpp test_profile.cpp)
    set_target_properties(regmap_ela_control_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(regmap_ela_control_tests PRIVATE RegMap::WorkbenchUi Qt6::Test)
    add_test(NAME regmap_ela_controls COMMAND regmap_ela_control_tests
        -o "${CMAKE_CURRENT_BINARY_DIR}/regmap_ela_controls.log,txt")
    set_tests_properties(regmap_ela_controls PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
endif()

if(TARGET RegMap::Cli)
    qt_add_executable(regmap_cli_enhancements_tests cli_enhancements_tests.cpp test_profile.cpp)
    set_target_properties(regmap_cli_enhancements_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(regmap_cli_enhancements_tests PRIVATE RegMap::Cli Qt6::Test ${REGMAP_XLSX_TARGET})
    target_compile_definitions(regmap_cli_enhancements_tests PRIVATE REGMAP_CLI_EXECUTABLE="$<TARGET_FILE:regmapc>")
    add_dependencies(regmap_cli_enhancements_tests regmapc)
    regmap_enable_warnings(regmap_cli_enhancements_tests)
    add_test(NAME regmap_cli_enhancements_tests COMMAND regmap_cli_enhancements_tests -o "${CMAKE_CURRENT_BINARY_DIR}/cli_enhancements.log,txt")
    set_tests_properties(regmap_cli_enhancements_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
endif()

if(TARGET RegMap::WorkbenchUi AND TARGET regmapc)
    qt_add_executable(regmap_xlsx_enum_links_tests xlsx_enum_links_tests.cpp test_profile.cpp)
    set_target_properties(regmap_xlsx_enum_links_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(regmap_xlsx_enum_links_tests PRIVATE RegMap::WorkbenchUi Qt6::Test ${REGMAP_XLSX_TARGET})
    target_compile_definitions(regmap_xlsx_enum_links_tests PRIVATE REGMAP_CLI_EXECUTABLE="$<TARGET_FILE:regmapc>")
    add_dependencies(regmap_xlsx_enum_links_tests regmapc)
    regmap_enable_warnings(regmap_xlsx_enum_links_tests)
    add_test(NAME regmap_xlsx_enum_links_tests COMMAND regmap_xlsx_enum_links_tests
        -o "${CMAKE_CURRENT_BINARY_DIR}/xlsx_enum_links.log,txt")
    set_tests_properties(regmap_xlsx_enum_links_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
endif()

if(WIN32 AND TARGET RegMap::WorkbenchUi)
    # The GUI test binaries share one runtime directory per configuration.
    add_custom_target(regmap_ela_test_runtime
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:regmap_gui_tests>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:ElaWidgetTools>" "$<TARGET_FILE_DIR:regmap_gui_tests>"
        DEPENDS ElaWidgetTools
        VERBATIM)
    get_property(test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS test_targets)
        get_target_property(libraries ${target} LINK_LIBRARIES)
        if("RegMap::WorkbenchUi" IN_LIST libraries)
            add_dependencies(${target} regmap_ela_test_runtime)
        endif()
    endforeach()
endif()
