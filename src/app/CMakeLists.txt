find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Concurrent)

add_library(
    regmap_workbench_ui
    STATIC
    application_identity.hpp
    address_space_view.cpp
    address_space_view.hpp
    bitfield_view.cpp
    bitfield_view.hpp
    main_window.cpp
    main_window_workflows.cpp
    main_window_collaboration.cpp
    main_window_deskgrid.cpp
    main_window.hpp
    workspace_inspection.cpp
    workspace_inspection.hpp
    project_controller.cpp
    project_controller.hpp
    project_target.cpp
    project_target.hpp
    source_navigation.cpp
    source_navigation.hpp
    startup_options.cpp
    startup_options.hpp
    table_selection_utils.cpp
    table_selection_utils.hpp
    workbench_theme.cpp
    workbench_theme.hpp
    suiteui_adapter.cpp
    suiteui_adapter.hpp
    workbench_controls.cpp
    workbench_controls.hpp
    workbench_feedback.cpp
    workbench_item_views.cpp
    workbench_panel_motion.cpp
    workbench_cell_editors.cpp
    workbench_window_chrome.cpp
)
add_library(RegMap::WorkbenchUi ALIAS regmap_workbench_ui)
if(SuiteApp_FOUND)
    target_sources(
        regmap_workbench_ui
        PRIVATE
            suite_integration.cpp
            suite_integration.hpp
    )
    target_link_libraries(regmap_workbench_ui PRIVATE SuiteApp::suiteapp)
endif()
set_target_properties(regmap_workbench_ui PROPERTIES AUTOMOC ON)
target_link_libraries(regmap_workbench_ui PUBLIC RegMap::Core Qt6::Widgets)
if(REGMAP_ENABLE_SUITEUI)
    target_link_libraries(regmap_workbench_ui PRIVATE SuiteUi::Controls)
    target_compile_definitions(regmap_workbench_ui PRIVATE REGMAP_ENABLE_SUITEUI=1)
    suiteui_install_notices(DESTINATION licenses/SuiteUi)
endif()
if(REGMAP_ENABLE_ELA)
    target_link_libraries(regmap_workbench_ui PRIVATE Ela::WidgetTools)
    target_compile_definitions(regmap_workbench_ui PRIVATE REGMAP_ENABLE_ELA=1)
    install(FILES
        "${PROJECT_SOURCE_DIR}/thirdparty/elawidgettools/LICENSE"
        "${PROJECT_SOURCE_DIR}/thirdparty/elawidgettools/UPSTREAM-REVISION.md"
        "${PROJECT_SOURCE_DIR}/thirdparty/elawidgettools/REGMAP-NOTICE.md"
        "${PROJECT_SOURCE_DIR}/thirdparty/elawidgettools/ZeroSlack-Apache-2.0.txt"
        "${PROJECT_SOURCE_DIR}/thirdparty/elawidgettools/Font/FontAwesome-LICENSE.txt"
        DESTINATION licenses/ElaWidgetTools COMPONENT Runtime)
    install(FILES "${PROJECT_SOURCE_DIR}/docs/ela-migration.md"
        "${PROJECT_SOURCE_DIR}/docs/ela-native-capabilities.md"
        DESTINATION docs COMPONENT Runtime)
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/thirdparty/elawidgettools/patches"
        DESTINATION licenses/ElaWidgetTools COMPONENT Runtime)
endif()
target_include_directories(regmap_workbench_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(regmap_workbench_ui PUBLIC cxx_std_20)
target_link_libraries(regmap_workbench_ui PRIVATE Qt6::Concurrent)
regmap_enable_warnings(regmap_workbench_ui)

qt_add_executable(regmap_workbench WIN32 main.cpp)
if(WIN32)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Network)
    target_sources(regmap_workbench PRIVATE deskgrid_session.cpp deskgrid_session.hpp)
    target_link_libraries(regmap_workbench PRIVATE Qt6::Network user32)
    configure_file(regmap_workbench_version.rc.in
        "${CMAKE_CURRENT_BINARY_DIR}/regmap_workbench_version.rc" @ONLY)
    target_sources(regmap_workbench PRIVATE regmap_workbench.rc
        "${CMAKE_CURRENT_BINARY_DIR}/regmap_workbench_version.rc")
endif()
qt_add_resources(
    regmap_workbench
    regmap_workbench_assets
    PREFIX "/icons"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets"
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/regmap_workbench_icon.png"
)
set_target_properties(regmap_workbench PROPERTIES AUTOMOC ON)
set_target_properties(regmap_workbench PROPERTIES OUTPUT_NAME Csrio)
target_link_libraries(regmap_workbench PRIVATE RegMap::WorkbenchUi)
target_compile_definitions(
    regmap_workbench
    PRIVATE REGMAP_APP_VERSION="${PROJECT_VERSION}"
)
if(SuiteApp_FOUND)
    target_compile_definitions(regmap_workbench PRIVATE REGMAP_HAS_SUITEAPP=1)
endif()
target_compile_features(regmap_workbench PRIVATE cxx_std_20)
regmap_enable_warnings(regmap_workbench)

if(REGMAP_ENABLE_ELA AND WIN32)
    add_custom_command(TARGET regmap_workbench POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:ElaWidgetTools> $<TARGET_FILE_DIR:regmap_workbench>)
    install(FILES $<TARGET_FILE:ElaWidgetTools> DESTINATION . COMPONENT Runtime)
endif()

if(WIN32)
    install(
        TARGETS regmap_workbench
        RUNTIME DESTINATION .
        COMPONENT Runtime
    )
    qt_generate_deploy_app_script(
        TARGET regmap_workbench
        OUTPUT_SCRIPT regmap_workbench_deploy_script
        NO_TRANSLATIONS
        DEPLOY_TOOL_OPTIONS "--include-plugins" "qoffscreen"
    )
    install(
        SCRIPT "${regmap_workbench_deploy_script}"
        COMPONENT Runtime
    )
    install(FILES
        "${PROJECT_SOURCE_DIR}/README.md"
        "${PROJECT_SOURCE_DIR}/LICENSE"
        "${PROJECT_SOURCE_DIR}/NOTICE"
        "${PROJECT_SOURCE_DIR}/THIRD-PARTY-NOTICES.md"
        DESTINATION . COMPONENT Runtime)
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/thirdparty/runtime-licenses/"
        DESTINATION licenses COMPONENT Runtime)
    install(FILES "${PROJECT_SOURCE_DIR}/docs/examples/cli-same-session.ps1"
        DESTINATION docs/examples COMPONENT Runtime)
    install(
        FILES "${PROJECT_SOURCE_DIR}/docs/cli.md"
            "${PROJECT_SOURCE_DIR}/docs/ASSET-PROVENANCE.md"
            "${PROJECT_SOURCE_DIR}/docs/PUBLIC-RELEASE-REVIEW.md"
        DESTINATION docs
        COMPONENT Runtime
    )
endif()
