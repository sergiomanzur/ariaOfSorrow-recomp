cmake_minimum_required(VERSION 3.20)
project(AriaRecomp VERSION 0.9.3 LANGUAGES C CXX)

add_compile_definitions(ARIA_RECOMP_VERSION="${PROJECT_VERSION}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    add_compile_options(/utf-8)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

find_package(Threads REQUIRED)

# Warn early if tracked submodule patches have not been applied yet.
set(_ARIA_GBARECOMP_RT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/gbarecomp/src/runtime/runtime.cpp")
if(EXISTS "${_ARIA_GBARECOMP_RT}")
    file(READ "${_ARIA_GBARECOMP_RT}" _ARIA_GBARECOMP_RT_SRC)
    string(FIND "${_ARIA_GBARECOMP_RT_SRC}" "opts.framebuffer_post_process" _ARIA_FB_HOOK_POS)
    if(_ARIA_FB_HOOK_POS EQUAL -1)
        message(WARNING
            "AriaRecomp: tracked submodule patches do not appear to be applied. "
            "Run `python3 scripts/apply_submodule_patches.py` before building.")
    endif()
    unset(_ARIA_GBARECOMP_RT_SRC)
    unset(_ARIA_FB_HOOK_POS)
endif()
unset(_ARIA_GBARECOMP_RT)

if(ANDROID)
    set(SDL_STATIC OFF CACHE BOOL "Build SDL static library" FORCE)
    set(SDL_SHARED ON CACHE BOOL "Build SDL shared library" FORCE)
    set(SDL_TEST OFF CACHE BOOL "Build SDL test" FORCE)
    add_subdirectory(third_party/SDL2 EXCLUDE_FROM_ALL)
endif()

# recomp-ui supplies the in-game settings overlay (ImGui). gbarecomp gates the
# whole surface on GBARECOMP_RUNTIME_UI_ROOT resolving to a checkout that has
# src/recomp_runtime_ui.h; without it every overlay code path compiles out and
# Esc simply quits. Point at the vendored copy when present so a plain
# `cmake -B build` gets the menu, while an external checkout can still override.
if(NOT GBARECOMP_RUNTIME_UI_ROOT AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/recomp-ui/src/recomp_runtime_ui.h")
    set(GBARECOMP_RUNTIME_UI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/recomp-ui"
        CACHE PATH "recomp-ui checkout providing the in-game settings overlay")
endif()

# Add GBARecomp Core Runtime
add_subdirectory(third_party/gbarecomp EXCLUDE_FROM_ALL)

# Include directories
include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/symbols
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/recomp_out
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/gbarecomp/src/armv4t
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/gbarecomp/src/gba
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/gbarecomp/src/runtime
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/gbarecomp/src/debug
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/gbarecomp/external/arm-recomp-core/profiles/armv4t_gba
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/gbarecomp/external/arm-recomp-core/include
)

# Core Runtime Library
add_library(aria_core STATIC
    src/core/rom_validator.cpp
    src/config/config_system.cpp
    src/input/action_system.cpp
    src/audio/audio_system.cpp
    src/audio/audio_decoders.cpp
    src/mods/mod_manager.cpp
    src/gameplay/achievement_system.cpp
    src/gameplay/castle_tracker.cpp
    src/gameplay/cheat_system.cpp
    src/gameplay/grant_system.cpp
    src/gameplay/practice_randomizer.cpp
    src/gameplay/qol_system.cpp
    src/graphics/adaptive_widescreen.cpp
    src/graphics/frame_interpolation.cpp
    src/graphics/hd_asset_pack.cpp
    src/graphics/hd_dialogue_parser.cpp
    src/graphics/hd_font_atlas.cpp
    src/graphics/combat_overlay.cpp
    src/net/soul_trade_net.cpp
    src/platform/accessibility_deck.cpp
    src/platform/diagnostics.cpp
    src/platform/rom_picker.cpp
    src/state/save_state_browser.cpp
    src/ui/title_settings_menu.cpp
)
target_link_libraries(aria_core PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(aria_core PUBLIC ws2_32 comdlg32 user32)
endif()
if(ANDROID)
    find_library(ARIA_ANDROID_LOG_LIB log REQUIRED)
    target_link_libraries(aria_core PUBLIC SDL2::SDL2 ${ARIA_ANDROID_LOG_LIB})
endif()

# Shards from Recompilation. The BIOS-side generated_bios/ sources are NOT
# globbed here: gbarecomp's own CMakeLists.txt already links them into
# gbarecomp_runtime, conditionally on bios_recompiled.cpp existing (it falls
# back to bios_dispatch_stub.cpp otherwise). Duplicating them into this target
# broke a fresh clone outright -- bios_dispatch_table.cpp is tracked upstream
# and unconditionally needs bios_recompiled.h, which only exists after running
# `gba_recompile --bios` locally, so an unconditional glob here failed to
# compile before that optional step was ever run.
file(GLOB ARIA_SHARDS
    "${CMAKE_CURRENT_SOURCE_DIR}/recomp_out/recompiled_*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/recomp_out/dispatch_table.cpp"
)

# Symbol tables only contain static-constructor self-registrations
# (gba_symbol_register_cart / gba_data_symbol_register_cart) that nothing
# references by symbol name, so they must be compiled directly into the game
# target rather than archived into libaria_shards.a (where linkers drop
# unreferenced archive members).
file(GLOB ARIA_SYMBOL_MAPS
    "${CMAKE_CURRENT_SOURCE_DIR}/recomp_out/symbol_map.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/recomp_out/data_symbol_map.cpp"
)

# ARIA_SHARDS is empty on a fresh clone: recomp_out/ is gitignored (it embeds
# a translation of this ROM's copyrighted machine code, so it can never be
# committed) and is produced by running gba_recompile against your own
# legally-dumped ROM -- see README.md's "Building" section for the exact
# command. aria_core and its unit tests need no ROM and stay buildable either
# way; only the game executable itself needs the recompiled shards.
if(ARIA_SHARDS)
add_library(aria_shards STATIC ${ARIA_SHARDS})

# Main Executable / Shared Library
if(ANDROID)
    add_library(main SHARED
        src/main.cpp
        src/audio/sdl_audio_output.cpp
        ${ARIA_SYMBOL_MAPS}
    )
    set(GAME_TARGET main)
else()
    add_executable(aria_recomp
        src/main.cpp
        src/audio/sdl_audio_output.cpp
        ${ARIA_SYMBOL_MAPS}
    )
    set(GAME_TARGET aria_recomp)
endif()

# In-game settings overlay. gbarecomp adds only the ImGui SDL_Renderer2 adapter
# to its runtime library; ImGui core, the SDL2 platform backend and recomp-ui's
# own overlay sources (recomp_runtime_ui.c, runtime_ui_imgui.cpp) are the game
# target's to provide, which is what this call does. recomp_ui.cmake is included
# here as well as inside gbarecomp because its RUI_* path variables are
# directory-scoped and would otherwise be empty at our call site.
#
# RECOMP_LAUNCHER comes along with the bundle and un-gates the pre-boot launcher
# block in a host main(). Ours (src/main.cpp) has no such block and never
# includes launcher_seam.h, so the define is inert and only the in-game overlay
# is built.
if(GBARECOMP_RUNTIME_UI_ROOT AND
   EXISTS "${GBARECOMP_RUNTIME_UI_ROOT}/recomp_ui.cmake")
    set(RECOMP_UI_ROOT "${GBARECOMP_RUNTIME_UI_ROOT}")
    include("${GBARECOMP_RUNTIME_UI_ROOT}/recomp_ui.cmake")
    recomp_target_launcher_ui(${GAME_TARGET} CONSOLE gba)
    # Aria's own Cheats/Quality-of-Life overlay rows. Needs recomp-ui's own
    # headers (RecompRuntimeUiItem), which recomp_target_launcher_ui just
    # added to this target -- kept out of aria_core so that library stays
    # buildable without an overlay checkout at all.
    target_sources(${GAME_TARGET} PRIVATE
        src/ui/settings_rows.cpp
        src/ui/feature_overlay.cpp
        src/ui/rom_picker_ui.cpp
        src/ui/save_state_browser_ui.cpp
        src/ui/castle_tracker_ui.cpp
        src/ui/title_settings_menu_ui.cpp
        src/graphics/display_filters.cpp
        src/graphics/hd_ui_system.cpp
        src/graphics/hd_background_system.cpp
        src/graphics/hd_asset_renderer.cpp
        src/graphics/hd_font_renderer.cpp
        src/graphics/combat_overlay_imgui.cpp
    )
    # recomp_target_launcher_ui pins the target to C++17; main.cpp uses C++20
    # (std::string::ends_with), so restore the project standard afterwards.
    set_target_properties(${GAME_TARGET} PROPERTIES
        CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    # recomp-ui is written for C++17, where u8"" literals are const char*.
    # C++20 retypes them to const char8_t*, which its ImGui glyph tables reject.
    # Disabling char8_t restores the C++17 meaning; nothing under src/ uses u8
    # literals, so this is confined to how those literals type.
    if(MSVC)
        target_compile_options(${GAME_TARGET} PRIVATE /Zc:char8_t-)
    else()
        target_compile_options(${GAME_TARGET} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-char8_t>)
    endif()
endif()

# Increase stack size for recompiled call frames
if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_link_options(${GAME_TARGET} PRIVATE -Wl,--stack,67108864)
elseif(MSVC)
    target_link_options(${GAME_TARGET} PRIVATE /STACK:67108864)
endif()

# Build as a GUI (not console) app. A console-subsystem exe spawns a real
# console window alongside the game window on every launch -- on Windows,
# closing that console sends CTRL_CLOSE_EVENT to the whole attached process
# and terminates it, so a player who (understandably) closes what looks like
# a stray debug window kills the game. src/main.cpp already calls
# AttachConsole(ATTACH_PARENT_PROCESS) and reopens stdout/stderr onto it, so a
# launch from an existing terminal still shows all diagnostic output; a plain
# double-click (no parent console to attach to) now shows only the game
# window, with no console window at all.
if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_link_options(${GAME_TARGET} PRIVATE -mwindows)
elseif(MSVC)
    target_link_options(${GAME_TARGET} PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
endif()

if(APPLE OR MSVC)
    target_link_libraries(${GAME_TARGET} PRIVATE
        aria_core
        aria_shards
        gbarecomp_runtime
        gbarecomp_armv4t
        gbarecomp_gba
        gbarecomp_debug
        gbarecomp_recompile_core
        gbarecomp_heal_gate
    )
else()
    target_link_libraries(${GAME_TARGET} PRIVATE
        -Wl,--start-group
        aria_core
        aria_shards
        gbarecomp_runtime
        gbarecomp_armv4t
        gbarecomp_gba
        gbarecomp_debug
        gbarecomp_recompile_core
        gbarecomp_heal_gate
        -Wl,--end-group
    )
endif()

if(ANDROID)
    find_library(ANDROID_LIB android REQUIRED)
    find_library(LOG_LIB log REQUIRED)
    target_link_libraries(${GAME_TARGET} PRIVATE
        SDL2::SDL2
        ${ANDROID_LIB}
        ${LOG_LIB}
    )
endif()
endif() # ARIA_SHARDS
if(NOT ARIA_SHARDS)
    message(STATUS
        "AriaRecomp: recomp_out/ is empty -- aria_recomp will not be built. "
        "Run gba_recompile against your own ROM first (README.md, 'Building'). "
        "aria_core and its unit tests build and run without a ROM.")
endif()

if(NOT ANDROID)
# Enable testing
enable_testing()

# Unit Tests
add_executable(test_rom_validator tests/test_rom_validator.cpp)
target_link_libraries(test_rom_validator PRIVATE aria_core)
add_test(NAME RomValidatorTest COMMAND test_rom_validator)

add_executable(test_config tests/test_config.cpp)
target_link_libraries(test_config PRIVATE aria_core)
add_test(NAME ConfigSystemTest COMMAND test_config)

add_executable(test_action_system tests/test_action_system.cpp)
target_link_libraries(test_action_system PRIVATE aria_core)
add_test(NAME ActionSystemTest COMMAND test_action_system)

add_executable(test_cheats_qol tests/test_cheats_qol.cpp)
target_link_libraries(test_cheats_qol PRIVATE aria_core)
add_test(NAME CheatsQolTest COMMAND test_cheats_qol)

add_executable(test_qol_suite tests/test_qol_suite.cpp)
target_link_libraries(test_qol_suite PRIVATE aria_core)
add_test(NAME QolSuiteTest COMMAND test_qol_suite)

add_executable(test_graphics_suite tests/test_graphics_suite.cpp)
target_link_libraries(test_graphics_suite PRIVATE aria_core gbarecomp_gba)
add_test(NAME GraphicsSuiteTest COMMAND test_graphics_suite)

add_executable(test_audio_system tests/test_audio_system.cpp)
target_link_libraries(test_audio_system PRIVATE aria_core)
add_test(NAME AudioSystemTest COMMAND test_audio_system)

add_executable(test_mod_manager tests/test_mod_manager.cpp)
target_link_libraries(test_mod_manager PRIVATE aria_core)
add_test(NAME ModManagerTest COMMAND test_mod_manager)

add_executable(test_practice_randomizer tests/test_practice_randomizer.cpp)
target_link_libraries(test_practice_randomizer PRIVATE aria_core)
add_test(NAME PracticeRandomizerTest COMMAND test_practice_randomizer)

add_executable(test_soul_trade_net tests/test_soul_trade_net.cpp)
target_link_libraries(test_soul_trade_net PRIVATE aria_core)
add_test(NAME SoulTradeNetTest COMMAND test_soul_trade_net)

add_executable(test_p9_polish tests/test_p9_polish.cpp)
target_link_libraries(test_p9_polish PRIVATE aria_core)
add_test(NAME P9PolishTest COMMAND test_p9_polish)

add_executable(test_hd_asset_pack tests/test_hd_asset_pack.cpp)
target_link_libraries(test_hd_asset_pack PRIVATE aria_core)
add_test(NAME HdAssetPackTest COMMAND test_hd_asset_pack)

add_executable(test_save_browser_qol tests/test_save_browser_qol.cpp)
target_link_libraries(test_save_browser_qol PRIVATE aria_core)
add_test(NAME SaveBrowserQolTest COMMAND test_save_browser_qol)

add_executable(test_castle_tracker tests/test_castle_tracker.cpp)
target_link_libraries(test_castle_tracker PRIVATE aria_core)
add_test(NAME CastleTrackerTest COMMAND test_castle_tracker)

add_executable(test_rom_picker tests/test_rom_picker.cpp)
target_link_libraries(test_rom_picker PRIVATE aria_core)
add_test(NAME RomPickerTest COMMAND test_rom_picker)

add_executable(test_title_menu tests/test_title_menu.cpp)
target_link_libraries(test_title_menu PRIVATE aria_core)
add_test(NAME TitleMenuTest COMMAND test_title_menu)
endif()
