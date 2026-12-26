# The touch HUD module (touch_hud.hpp): the race HUD choice (classic / touch), the touch controls drawn over the game, the HUD lab, the race HUD
# the game shows (race_hud.hpp). Added by the root CMakeLists inside the 64-bit NUE block, linked into nfsu2_launcher64. Portable: NUE and the
# platform API only. Its tools (art, editor, lab commands) are in tools/, its documentation in HUD_LAB.md.
set(NFSU2_ROOT "${PROJECT_SOURCE_DIR}")
set(TOUCH_HUD_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${NFSU2_ROOT}" "${NFSU2_ROOT}/third_party/nue-engine/src/legacy/d3d9/include")

# Plain logic, tested without a window or the game.
add_library(nfsu2_touch_hud_logic STATIC hud_mode.cpp touch_layout.cpp hud_lab.cpp hud_lab_image.cpp race_hud.cpp touch_settings.cpp touch_controls.cpp game_actions.cpp tap_click.cpp main_menu_bar.cpp)
set_property(TARGET nfsu2_touch_hud_logic PROPERTY INCLUDE_DIRECTORIES "")   # NUE's headers, not the in-tree copy
target_include_directories(nfsu2_touch_hud_logic PUBLIC ${TOUCH_HUD_INCLUDES})

foreach(test hud_mode touch_layout hud_lab race_hud touch_settings touch_controls game_actions tap_click main_menu_bar)
    add_executable(${test}_tests ${test}_tests.cpp)
    set_property(TARGET ${test}_tests PROPERTY INCLUDE_DIRECTORIES "")
    target_link_libraries(${test}_tests PRIVATE nfsu2_touch_hud_logic)
    add_test(NAME ${test} COMMAND ${test}_tests)
endforeach()

# The part that runs with the game: the overlay on NUE's Direct3D 9 layer, the lab's glue (every platform: [touch] hud_layout uses it while
# playing, Android included) and the launcher's entry point.
# overlay_image: PNGs drawn over the frame, also for the portrait menu's backdrop (modules/portrait/hub_backdrop.hpp).
set(TOUCH_HUD_SOURCES touch_hud.cpp overlay_image.cpp touch_overlay.cpp "${NFSU2_ROOT}/modules/portrait/hub_backdrop.cpp" game_trace.cpp hud_lab_glue.cpp)
add_library(nfsu2_touch_hud STATIC ${TOUCH_HUD_SOURCES})
set_property(TARGET nfsu2_touch_hud PROPERTY INCLUDE_DIRECTORIES "")
target_include_directories(nfsu2_touch_hud PUBLIC ${TOUCH_HUD_INCLUDES})
target_link_libraries(nfsu2_touch_hud PUBLIC nfsu2_touch_hud_logic nfsu2_platform_nue nfsu2_fast64)
