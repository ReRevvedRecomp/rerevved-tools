add_executable(rerevved_tools_asset_pack_tests tests/asset_pack_tests.cpp)
target_link_libraries(rerevved_tools_asset_pack_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_asset_pack_tests)
add_test(NAME rerevved_tools_asset_pack COMMAND rerevved_tools_asset_pack_tests)

add_executable(rerevved_tools_content_tests
    ${REREVVED_TOOLS_CONTENT_SOURCES}
    src/app/workshop/leader_viewer.cpp
    src/app/workshop/model_raster.cpp
    tests/content_tests.cpp
)
target_include_directories(rerevved_tools_content_tests PRIVATE src src/app)
target_link_libraries(rerevved_tools_content_tests PRIVATE rerevved_tools_core rerevved_tools_stb_image_write)
rerevved_tools_enable_warnings(rerevved_tools_content_tests)
add_test(NAME rerevved_tools_content COMMAND rerevved_tools_content_tests)

add_executable(rerevved_tools_workshop_tab_tests
    src/app/ui/native_dialog.cpp
    src/app/ui/path_modal.cpp
    src/app/ui/ui_theme.cpp
    src/app/ui/ui_widgets.cpp
    src/app/workshop/leader_viewer.cpp
    src/app/workshop/leaders_tab.cpp
    src/app/workshop/model_raster.cpp
    tests/workshop_tab_tests.cpp
)
target_include_directories(rerevved_tools_workshop_tab_tests PRIVATE src src/app)
target_link_libraries(rerevved_tools_workshop_tab_tests PRIVATE rerevved_tools_core rerevved_tools_imgui rerevved_tools_fonts)
if(WIN32)
    target_link_libraries(rerevved_tools_workshop_tab_tests PRIVATE ole32 shell32 uuid)
endif()
rerevved_tools_enable_warnings(rerevved_tools_workshop_tab_tests)
add_test(NAME rerevved_tools_workshop_tab COMMAND rerevved_tools_workshop_tab_tests)

add_executable(rerevved_tools_civilization_tests
    ${REREVVED_TOOLS_CONTENT_SOURCES}
    tests/civilization_tests.cpp
)
target_include_directories(rerevved_tools_civilization_tests PRIVATE src)
target_link_libraries(rerevved_tools_civilization_tests PRIVATE rerevved_tools_core rerevved_tools_stb_image_write)
rerevved_tools_enable_warnings(rerevved_tools_civilization_tests)
add_test(NAME rerevved_tools_civilization COMMAND rerevved_tools_civilization_tests)

add_executable(rerevved_tools_gr2_tests tests/gr2_tests.cpp)
target_include_directories(rerevved_tools_gr2_tests PRIVATE src)
target_link_libraries(rerevved_tools_gr2_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_gr2_tests)
add_test(NAME rerevved_tools_gr2 COMMAND rerevved_tools_gr2_tests)

add_executable(rerevved_tools_creator_tests
    src/app/map/creator_workspace.cpp
    tests/creator_tests.cpp
)
target_include_directories(rerevved_tools_creator_tests PRIVATE src/app)
target_link_libraries(rerevved_tools_creator_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_creator_tests)
add_test(NAME rerevved_tools_creator COMMAND rerevved_tools_creator_tests)

add_executable(rerevved_tools_map_image_tests
    src/app/map/creator_workspace.cpp
    src/app/inspect/dds_viewer.cpp
    src/app/inspect/document_workspace.cpp
    src/app/map/map_images.cpp
    src/app/inspect/nif_preview_layout.cpp
    src/app/ui/path_modal.cpp
    src/app/map/scenario_form.cpp
    src/app/ui/native_dialog.cpp
    src/app/ui/ui_theme.cpp
    src/app/ui/ui_widgets.cpp
    tests/map_image_tests.cpp
)
target_include_directories(rerevved_tools_map_image_tests PRIVATE src/app)
target_link_libraries(rerevved_tools_map_image_tests PRIVATE rerevved_tools_core rerevved_tools_imgui rerevved_tools_fonts)
if(WIN32)
    target_link_libraries(rerevved_tools_map_image_tests PRIVATE ole32 shell32 uuid)
endif()
rerevved_tools_enable_warnings(rerevved_tools_map_image_tests)
add_test(NAME rerevved_tools_map_image COMMAND rerevved_tools_map_image_tests)

add_executable(rerevved_tools_smoke_input_tests
    src/app/smoke/smoke_input.cpp
    tests/smoke_input_tests.cpp
)
target_include_directories(rerevved_tools_smoke_input_tests PRIVATE src/app)
target_link_libraries(rerevved_tools_smoke_input_tests PRIVATE rerevved_tools_imgui)
rerevved_tools_enable_warnings(rerevved_tools_smoke_input_tests)
add_test(NAME rerevved_tools_smoke_input COMMAND rerevved_tools_smoke_input_tests)

add_executable(rerevved_tools_map_editor_tests
    src/app/map/creator_workspace.cpp
    src/app/map/map_edit_model.cpp
    tests/map_editor_tests.cpp
)
target_include_directories(rerevved_tools_map_editor_tests PRIVATE src/app)
target_link_libraries(rerevved_tools_map_editor_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_map_editor_tests)
add_test(NAME rerevved_tools_map_editor COMMAND rerevved_tools_map_editor_tests)

add_executable(rerevved_tools_map_draft_tests
    src/app/map/map_draft_store.cpp
    tests/map_draft_tests.cpp
)
target_include_directories(rerevved_tools_map_draft_tests PRIVATE src/app)
target_link_libraries(rerevved_tools_map_draft_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_map_draft_tests)
add_test(NAME rerevved_tools_map_draft COMMAND rerevved_tools_map_draft_tests)

add_executable(rerevved_tools_map_wizard_tests
    src/app/map/map_wizard.cpp
    tests/map_wizard_tests.cpp
)
target_include_directories(rerevved_tools_map_wizard_tests PRIVATE src/app)
target_link_libraries(rerevved_tools_map_wizard_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_map_wizard_tests)
add_test(NAME rerevved_tools_map_wizard COMMAND rerevved_tools_map_wizard_tests)

add_executable(rerevved_tools_scenario_form_tests
    src/app/map/creator_workspace.cpp
    src/app/map/scenario_form.cpp
    tests/scenario_form_tests.cpp
)
target_include_directories(rerevved_tools_scenario_form_tests PRIVATE src/app)
target_link_libraries(rerevved_tools_scenario_form_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_scenario_form_tests)
add_test(NAME rerevved_tools_scenario_form COMMAND rerevved_tools_scenario_form_tests)

add_executable(rerevved_tools_map_pack_export_tests
    src/app/map/creator_workspace.cpp
    src/app/map/map_edit_model.cpp
    src/app/map/map_pack_export.cpp
    src/app/map/scenario_form.cpp
    tests/map_pack_export_tests.cpp
)
target_include_directories(rerevved_tools_map_pack_export_tests PRIVATE src/app)
target_link_libraries(rerevved_tools_map_pack_export_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_map_pack_export_tests)
add_test(NAME rerevved_tools_map_pack_export COMMAND rerevved_tools_map_pack_export_tests)

add_executable(rerevved_tools_map_suite_tests ${REREVVED_TOOLS_MAP_SUITE_SOURCES} tests/map_suite_tests.cpp)
target_include_directories(rerevved_tools_map_suite_tests PRIVATE src/app)
target_link_libraries(rerevved_tools_map_suite_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_map_suite_tests)
add_test(NAME rerevved_tools_map_suite COMMAND rerevved_tools_map_suite_tests)

add_executable(rerevved_tools_fpk_writer_tests tests/fpk_writer_tests.cpp)
target_link_libraries(rerevved_tools_fpk_writer_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_fpk_writer_tests)
add_test(NAME rerevved_tools_fpk_writer COMMAND rerevved_tools_fpk_writer_tests)

add_executable(rerevved_tools_scenario_tests tests/scenario_tests.cpp)
target_link_libraries(rerevved_tools_scenario_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_scenario_tests)
add_test(NAME rerevved_tools_scenario COMMAND rerevved_tools_scenario_tests)

add_executable(rerevved_tools_texture_tests tests/texture_tests.cpp)
target_link_libraries(rerevved_tools_texture_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_texture_tests)
add_test(NAME rerevved_tools_texture COMMAND rerevved_tools_texture_tests)

add_executable(rerevved_tools_xbox_texture_tests tests/xbox_texture_tests.cpp)
target_link_libraries(rerevved_tools_xbox_texture_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_xbox_texture_tests)
add_test(NAME rerevved_tools_xbox_texture COMMAND rerevved_tools_xbox_texture_tests)
add_executable(rerevved_tools_xbox_dds_tests tests/xbox_dds_tests.cpp)
target_link_libraries(rerevved_tools_xbox_dds_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_xbox_dds_tests)
add_test(NAME rerevved_tools_xbox_dds_tests COMMAND rerevved_tools_xbox_dds_tests)

add_executable(rerevved_tools_heights_dds_tests tests/heights_dds_tests.cpp)
target_link_libraries(rerevved_tools_heights_dds_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_heights_dds_tests)
add_test(NAME rerevved_tools_heights_dds COMMAND rerevved_tools_heights_dds_tests)

add_executable(rerevved_tools_terrain_dds_tests tests/terrain_dds_tests.cpp)
target_link_libraries(rerevved_tools_terrain_dds_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_terrain_dds_tests)
add_test(NAME rerevved_tools_terrain_dds COMMAND rerevved_tools_terrain_dds_tests)

add_executable(rerevved_tools_terrain_generator_tests tests/terrain_generator_tests.cpp)
target_link_libraries(rerevved_tools_terrain_generator_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_terrain_generator_tests)
add_test(NAME rerevved_tools_terrain_generator COMMAND rerevved_tools_terrain_generator_tests)

add_executable(rerevved_tools_tests
    src/app/inspect/archive_navigation.cpp
    src/app/inspect/asset_inspector_format.cpp
    src/app/inspect/document_workspace.cpp
    src/app/inspect/inspection_format.cpp
    src/app/inspect/inspector_navigation.cpp
    src/app/inspect/nif_inspector_format.cpp
    src/app/inspect/nif_preview_layout.cpp
    tests/tools_tests.cpp
)
target_include_directories(rerevved_tools_tests PRIVATE src/app)
target_link_libraries(rerevved_tools_tests PRIVATE rerevved_tools_core)
rerevved_tools_enable_warnings(rerevved_tools_tests)
add_test(NAME rerevved_tools COMMAND rerevved_tools_tests)
add_executable(rerevved_source_browser_tests
    src/app/inspect/source_browser.cpp
    tests/source_browser_tests.cpp
)
target_include_directories(rerevved_source_browser_tests PRIVATE src/app)
target_link_libraries(rerevved_source_browser_tests PRIVATE Threads::Threads)
rerevved_tools_enable_warnings(rerevved_source_browser_tests)
add_test(NAME rerevved_source_browser COMMAND rerevved_source_browser_tests)

add_executable(rerevved_tools_figure_tests
    ${REREVVED_TOOLS_CONTENT_SOURCES}
    tests/figure_tests.cpp
)
target_include_directories(rerevved_tools_figure_tests PRIVATE src)
target_link_libraries(rerevved_tools_figure_tests PRIVATE rerevved_tools_core rerevved_tools_stb_image_write)
rerevved_tools_enable_warnings(rerevved_tools_figure_tests)
add_test(NAME rerevved_tools_figure COMMAND rerevved_tools_figure_tests)
