cmake_minimum_required(VERSION 3.18)
project(SonicRushPort VERSION 1.2.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

set(DC_GAME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/dreamcast/dreamcast/game")
set(DC_STAGES_INC "${CMAKE_CURRENT_SOURCE_DIR}/dreamcast/tools/dreamcast/stages")
set(PLATFORM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/platform")
set(COMPAT_DIR "${PLATFORM_DIR}/compat")

# Required by original DS/Dreamcast fixed-point arithmetic (signed wrap-around)
set(SR_COMMON_FLAGS
    -fwrapv
    -Wall
    -Wno-unused-parameter
    -Wno-unused-function
    -Wno-sign-compare
    -Wpointer-to-int-cast
    -Wint-to-pointer-cast
)

# ----------------------------------------------------------------------------
# SDL2 discovery (MSYS2 / Linux / macOS / Android SDL2 subproject)
# ----------------------------------------------------------------------------
if(ANDROID)
    set(SDL2_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/third_party/SDL2" CACHE PATH "Path to SDL2 source tree for Android")
    if(NOT EXISTS "${SDL2_SRC_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "SDL2 source tree not found at '${SDL2_SRC_DIR}'. Download SDL2 2.32.x there or pass -DSDL2_SRC_DIR=...")
    endif()
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    add_subdirectory("${SDL2_SRC_DIR}" "${CMAKE_BINARY_DIR}/SDL2" EXCLUDE_FROM_ALL)
    # SDL assertion messages can otherwise expose the builder's full path.
    if(TARGET SDL2)
        target_compile_options(SDL2 PRIVATE "-ffile-prefix-map=${SDL2_SRC_DIR}=SDL2")
    endif()
    set(SR_SDL2_TARGET SDL2::SDL2)
else()
    find_package(SDL2 CONFIG QUIET)
    if(TARGET SDL2::SDL2)
        set(SR_SDL2_TARGET SDL2::SDL2)
    else()
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
        set(SR_SDL2_TARGET PkgConfig::SDL2)
    endif()
endif()

# ----------------------------------------------------------------------------
# 1. Portable 3D model runtime (compiled WITHOUT _arch_dreamcast to disable
#    SH-4 inline assembly and 32-bit store-queue pointer casts).
# ----------------------------------------------------------------------------
add_library(srdc_model STATIC
    "${DC_GAME_DIR}/model/model.c"
)
target_include_directories(srdc_model PRIVATE
    "${COMPAT_DIR}"
    "${DC_STAGES_INC}"
)
target_compile_options(srdc_model PRIVATE
    ${SR_COMMON_FLAGS}
    -include "${COMPAT_DIR}/srdc_platform_prefix.h"
)

# ----------------------------------------------------------------------------
# 2. Core game logic from dreamcast/dreamcast/game/
# ----------------------------------------------------------------------------
file(GLOB SR_PLAYER_SRCS   "${DC_GAME_DIR}/player/dcp_*.c")
file(GLOB SR_OBJECTS_SRCS  "${DC_GAME_DIR}/objects/obj_*.c")
file(GLOB SR_UI_SRCS       "${DC_GAME_DIR}/ui/ui_*.c")
file(GLOB SR_BOSS_SRCS     "${DC_GAME_DIR}/boss/boss*.c")
file(GLOB SR_MENUS_SRCS    "${DC_GAME_DIR}/menus/mn_*.c")
file(GLOB SR_SPECIAL_SRCS  "${DC_GAME_DIR}/special/sp_*.c")
file(GLOB SR_CUTSCENE_SRCS "${DC_GAME_DIR}/cutscene/cs_*.c")

set(SR_GAME_SRCS
    "${DC_GAME_DIR}/src/main.c"
    "${DC_GAME_DIR}/engine/level.c"
    "${DC_GAME_DIR}/engine/pak.c"
    ${SR_PLAYER_SRCS}
    ${SR_OBJECTS_SRCS}
    ${SR_UI_SRCS}
    "${DC_GAME_DIR}/sound/snd_bank.c"
    "${DC_GAME_DIR}/sound/snd_drv.c"
    "${DC_GAME_DIR}/sound/snd_nns.c"
    "${DC_GAME_DIR}/sound/sound.c"
    "${DC_GAME_DIR}/sound/sound_hooks.c"
    "${DC_GAME_DIR}/sound/bgm.c"
    ${SR_BOSS_SRCS}
    ${SR_MENUS_SRCS}
    "${DC_GAME_DIR}/save/save.c"
    ${SR_SPECIAL_SRCS}
    ${SR_CUTSCENE_SRCS}
    "${DC_GAME_DIR}/demo/demo.c"
    "${DC_GAME_DIR}/camera/camera.c"
    "${DC_GAME_DIR}/zonefx/zonefx.c"
    "${DC_GAME_DIR}/vs/vs.c"
    "${DC_GAME_DIR}/vs/vs_cpu.c"
)

# Wrap upstream main() so platform/main_pc.c parses CLI flags and initializes SDL2/FS/save first
set_source_files_properties("${DC_GAME_DIR}/src/main.c" PROPERTIES
    COMPILE_DEFINITIONS "main=srdc_game_main"
)
# Capture the original port's stage-load results and palette warnings without
# redirecting the process console (or recording arbitrary game text).
set_property(SOURCE "${DC_GAME_DIR}/src/main.c" "${DC_GAME_DIR}/zonefx/zonefx.c"
    APPEND PROPERTY COMPILE_OPTIONS "-include" "${PLATFORM_DIR}/compat/game_log.h")
set_property(SOURCE "${PLATFORM_DIR}/diagnostics.c"
    APPEND PROPERTY COMPILE_DEFINITIONS "SRPC_VERSION=\"${PROJECT_VERSION}\"")

add_library(srdc_game STATIC ${SR_GAME_SRCS})
target_include_directories(srdc_game PRIVATE
    "${COMPAT_DIR}"
    "${DC_STAGES_INC}"
)
target_compile_definitions(srdc_game PRIVATE
    _arch_dreamcast
)
target_compile_options(srdc_game PRIVATE
    ${SR_COMMON_FLAGS}
    -include "${COMPAT_DIR}/srdc_platform_prefix.h"
)

# ----------------------------------------------------------------------------
# 3. Cross-platform abstraction layer (platform/)
# ----------------------------------------------------------------------------
set(MOD_DIR "${PLATFORM_DIR}/mods")
add_library(srdc_mods STATIC
    "${MOD_DIR}/mods.c"
    "${MOD_DIR}/mod_io.c"
    "${MOD_DIR}/mod_package.c"
    "${MOD_DIR}/mod_install.c"
    "${MOD_DIR}/mod_zip.c"
)
target_include_directories(srdc_mods PUBLIC "${MOD_DIR}")
target_compile_options(srdc_mods PRIVATE -Wall -Wextra)
if(ANDROID)
    target_link_libraries(srdc_mods PUBLIC z)
else()
    if(MINGW)
        # Keep the game and CLI portable without an additional zlib1.dll.
        find_library(ZLIB_LIBRARY NAMES libz.a)
    endif()
    find_package(ZLIB REQUIRED)
    target_link_libraries(srdc_mods PUBLIC ZLIB::ZLIB)
    add_executable(srdc_mod_cli "${MOD_DIR}/mod_cli.c")
    target_link_libraries(srdc_mod_cli PRIVATE srdc_mods)
    target_compile_options(srdc_mod_cli PRIVATE -Wall -Wextra)
    # Optional launcher, built explicitly so the game and CLI need no Rust/Node.
    set(SR_LAUNCHER_DIR "${PLATFORM_DIR}/launcher")
    set(SR_LAUNCHER_DISC "${CMAKE_CURRENT_SOURCE_DIR}/build/disc" CACHE PATH "Local disc with original menu art")
    set(SR_CARGO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/launcher")
    add_custom_target(launcher_art
        COMMAND node "${SR_LAUNCHER_DIR}/tools/prepare-art.mjs"
                "${SR_LAUNCHER_DISC}" "${SR_LAUNCHER_DIR}/web/launcher"
        VERBATIM
    )
    add_custom_target(sonicrush_launcher
        COMMAND cargo build --release --locked --manifest-path "${SR_LAUNCHER_DIR}/src-tauri/Cargo.toml"
                --target-dir "${SR_CARGO_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SR_CARGO_DIR}/release/sonicrush-launcher${CMAKE_EXECUTABLE_SUFFIX}"
                "$<TARGET_FILE_DIR:sonicrush>"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${PLATFORM_DIR}/android/app/src/main/assets/vs" "$<TARGET_FILE_DIR:sonicrush>/vs"
        DEPENDS sonicrush srdc_mod_cli srdc_import_cli
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        VERBATIM
    )
    # Importing a ROM should never be a prerequisite for building the port.
    # launcher_art is an explicit, local-only option.
    include(CTest)
    if(BUILD_TESTING)
        add_executable(controller_input "${PLATFORM_DIR}/tests/test-input.c")
        target_link_libraries(controller_input PRIVATE ${SR_SDL2_TARGET})
        add_test(NAME controller_input COMMAND controller_input)
        # Exercise the same on-disk format as the launchers using only synthetic data.
        set(SAVE_TEST_ROOT "${CMAKE_CURRENT_BINARY_DIR}/save-tests")
        file(MAKE_DIRECTORY "${SAVE_TEST_ROOT}/build/transfer")
        add_executable(save_fixture "${PLATFORM_DIR}/tests/check-save.c" "${DC_GAME_DIR}/save/save.c")
        target_include_directories(save_fixture PRIVATE "${DC_GAME_DIR}/save")
        add_executable(save_storage "${PLATFORM_DIR}/tests/test-atomic.c" "${DC_GAME_DIR}/save/save.c")
        target_compile_definitions(save_storage PRIVATE _arch_dreamcast)
        target_link_libraries(save_storage PRIVATE srdc_mods)
        add_test(NAME save_fixture COMMAND save_fixture --generate)
        add_test(NAME save_storage COMMAND save_storage)
        set_tests_properties(save_fixture save_storage PROPERTIES WORKING_DIRECTORY "${SAVE_TEST_ROOT}")
        set_tests_properties(save_fixture PROPERTIES FIXTURES_SETUP save_images)
        set_tests_properties(save_storage PROPERTIES FIXTURES_REQUIRED save_images)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME mod_manager COMMAND "${Python3_EXECUTABLE}"
                "${MOD_DIR}/tests/test_manager.py" $<TARGET_FILE:srdc_mod_cli>)
            set(SR_TEST_DISC "${CMAKE_CURRENT_SOURCE_DIR}/build/disc" CACHE PATH "Local disc for game smoke test")
            if(EXISTS "${SR_TEST_DISC}/objects/stage00.pak")
                if(EXISTS "${SR_TEST_DISC}/music/st/z1s_00.wav")
                    add_test(NAME audio_levels COMMAND "${Python3_EXECUTABLE}"
                        "${PLATFORM_DIR}/tests/test_audio.py" $<TARGET_FILE:srdc_mod_cli>
                        $<TARGET_FILE:sonicrush> "${SR_TEST_DISC}")
                endif()
                if(EXISTS "${SR_TEST_DISC}/menus/font8.bin")
                    add_test(NAME launcher_art_decode COMMAND "${Python3_EXECUTABLE}"
                        "${PLATFORM_DIR}/tests/test_launcher_art.py" $<TARGET_FILE:srdc_import_cli>
                        "${SR_TEST_DISC}")
                endif()
                add_test(NAME mod_game COMMAND "${Python3_EXECUTABLE}"
                    "${MOD_DIR}/tests/test_game.py" $<TARGET_FILE:srdc_mod_cli>
                    $<TARGET_FILE:sonicrush> "${SR_TEST_DISC}")
                if(EXISTS "${SR_TEST_DISC}/player/son.dca")
                    add_executable(relay_poses "${MOD_DIR}/examples/relay/check_poses.c")
                    target_include_directories(relay_poses PRIVATE "${DC_GAME_DIR}/model")
                    target_link_libraries(relay_poses PRIVATE srdc_model m)
                    add_test(NAME mod_relay COMMAND "${Python3_EXECUTABLE}"
                        "${MOD_DIR}/tests/test_relay.py" $<TARGET_FILE:srdc_mod_cli>
                        $<TARGET_FILE:sonicrush> $<TARGET_FILE:relay_poses> "${SR_TEST_DISC}")
                endif()
            endif()
        endif()
    endif()
endif()

set(SR_PLATFORM_SRCS
    "${PLATFORM_DIR}/diagnostics.c"
    "${PLATFORM_DIR}/fs_pc.c"
    "${PLATFORM_DIR}/save_pc.c"
    "${PLATFORM_DIR}/input_sdl.c"
    "${PLATFORM_DIR}/render_gl.c"
    "${PLATFORM_DIR}/model_gl.c"
    "${PLATFORM_DIR}/audio_sdl.c"
)

if(ANDROID)
    add_library(sonicrush SHARED
        "${PLATFORM_DIR}/main_pc.c"
        ${SR_PLATFORM_SRCS}
    )
    set(SR_GL_LIBS GLESv2 log android)
    # Android 15+ 16 KB page-size alignment for native shared libraries
    target_link_options(sonicrush PRIVATE -Wl,-z,max-page-size=16384)
else()
    add_executable(sonicrush
        "${PLATFORM_DIR}/main_pc.c"
        ${SR_PLATFORM_SRCS}
    )
    # Both the launcher and game load the same offline SDL mappings. The optional
    # gamecontrollerdb.user.txt beside them belongs to the player.
    set(SR_PAD_DB "${PLATFORM_DIR}/controllerdb")
    set_property(TARGET sonicrush APPEND PROPERTY LINK_DEPENDS
        "${SR_PAD_DB}/gamecontrollerdb.txt" "${SR_PAD_DB}/LICENSE")
    add_custom_command(TARGET sonicrush POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:sonicrush>/licenses"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SR_PAD_DB}/gamecontrollerdb.txt" "$<TARGET_FILE_DIR:sonicrush>/gamecontrollerdb.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SR_PAD_DB}/LICENSE" "$<TARGET_FILE_DIR:sonicrush>/licenses/SDL_GameControllerDB.txt"
        VERBATIM
    )
    if(WIN32)
        set(SR_GL_LIBS opengl32)
        enable_language(RC)
        set(SR_ICON "${SR_LAUNCHER_DIR}/src-tauri/icons/launcher.ico")
        if(NOT EXISTS "${SR_ICON}")
            set(SR_ICON "${SR_LAUNCHER_DIR}/src-tauri/icons/icon.ico")
        endif()
        configure_file("${PLATFORM_DIR}/game.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/game.rc" @ONLY)
        set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/game.rc" PROPERTIES OBJECT_DEPENDS "${SR_ICON}")
        target_sources(sonicrush PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/game.rc")
    elseif(APPLE)
        find_library(SR_GL_LIBS OpenGL REQUIRED)
    else()
        find_package(OpenGL REQUIRED)
        set(SR_GL_LIBS OpenGL::GL)
    endif()
endif()

target_include_directories(sonicrush PRIVATE
    "${PLATFORM_DIR}"
    "${COMPAT_DIR}"
    "${DC_STAGES_INC}"
)
target_compile_options(sonicrush PRIVATE
    ${SR_COMMON_FLAGS}
)

# Wrap model.c load/free/draw and snd_drv_* entry points without modifying dreamcast/ sources.
target_link_options(sonicrush PRIVATE
    -Wl,--wrap=pak_load
    -Wl,--wrap=pak_prefetch
    -Wl,--wrap=dcm_model_load
    -Wl,--wrap=dcm_model_free
    -Wl,--wrap=dcm_draw
    -Wl,--wrap=dcm_draw_ex
    -Wl,--wrap=dcm_set_color_shift
    -Wl,--wrap=snd_drv_init
    -Wl,--wrap=snd_drv_prepare_seq
    -Wl,--wrap=snd_drv_start_prepared
    -Wl,--wrap=snd_drv_stop_seq
    -Wl,--wrap=snd_drv_pause_seq
    -Wl,--wrap=snd_drv_player_notes
    -Wl,--wrap=snd_drv_player_active
    -Wl,--wrap=snd_drv_set_master
    -Wl,--wrap=snd_drv_set_player_volume
    -Wl,--wrap=snd_drv_set_player_prio
    -Wl,--wrap=snd_drv_set_track_pan
    -Wl,--wrap=snd_drv_set_tempo_ratio
    -Wl,--wrap=snd_drv_set_next_bank
    -Wl,--wrap=snd_drv_forget_bank
    -Wl,--wrap=snd_drv_set_alloc_mask
    -Wl,--wrap=snd_drv_frame
    -Wl,--wrap=snd_drv_flush
    -Wl,--wrap=snd_drv_stop_all
    -Wl,--wrap=snd_drv_set_fade
    -Wl,--wrap=snd_drv_trace
)

# Static libs mutually reference each other (game <-> platform <-> model)
target_link_libraries(sonicrush PRIVATE
    -Wl,--start-group
    srdc_game
    srdc_model
    -Wl,--end-group
    srdc_mods
    ${SR_SDL2_TARGET}
    ${SR_GL_LIBS}
    m
)

# Copy SDL2.dll next to executable on Windows (MinGW / MSYS2) if found
if(WIN32)
    find_file(SR_SDL2_DLL NAMES SDL2.dll HINTS "C:/msys64/ucrt64/bin" "C:/msys64/mingw64/bin")
    if(SR_SDL2_DLL)
        add_custom_command(TARGET sonicrush POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SR_SDL2_DLL}" "$<TARGET_FILE_DIR:sonicrush>"
            VERBATIM)
        if(TARGET controller_input)
            # The test and game share SDL2.dll and the offline mapping database.
            add_dependencies(controller_input sonicrush)
        endif()
    endif()
endif()

# ----------------------------------------------------------------------------
# 4. Pure-C asset importer library (PC launcher + Android JNI/SAF) & test CLI
# ----------------------------------------------------------------------------
add_library(srdc_importer STATIC
    "${PLATFORM_DIR}/importer/launcher_art.c"
    "${PLATFORM_DIR}/importer/sha1.c"
    "${PLATFORM_DIR}/importer/nds_rom.c"
    "${PLATFORM_DIR}/importer/mkpak.c"
    "${PLATFORM_DIR}/importer/ds_prim.c"
    "${PLATFORM_DIR}/importer/conv_tables.c"
    "${PLATFORM_DIR}/importer/conv_stages.c"
    "${PLATFORM_DIR}/importer/conv_sprites.c"
    "${PLATFORM_DIR}/importer/conv_objects.c"
    "${PLATFORM_DIR}/importer/conv_ui.c"
    "${PLATFORM_DIR}/importer/conv_boss.c"
    "${PLATFORM_DIR}/importer/conv_menus.c"
    "${PLATFORM_DIR}/importer/conv_special.c"
    "${PLATFORM_DIR}/importer/conv_cutscene.c"
    "${PLATFORM_DIR}/importer/g3d_parse.c"
    "${PLATFORM_DIR}/importer/conv_models.c"
    "${PLATFORM_DIR}/importer/sseqrender_lib.c"
    "${PLATFORM_DIR}/importer/conv_audio.c"
    "${PLATFORM_DIR}/importer/import_all.c"
)
# Upstream dreamcast/tools/dreamcast/audio/sseqrender.c is compiled unmodified via sseqrender_lib.c
set_source_files_properties("${PLATFORM_DIR}/importer/sseqrender_lib.c" PROPERTIES
    COMPILE_OPTIONS "-Wno-unused-function;-Wno-sign-compare"
)
target_include_directories(srdc_importer PUBLIC
    "${PLATFORM_DIR}/importer"
)
target_link_libraries(srdc_importer PUBLIC m)
if(NOT WIN32 AND NOT ANDROID)
    find_package(Threads REQUIRED)
    target_link_libraries(srdc_importer PUBLIC Threads::Threads)
endif()
target_compile_options(srdc_importer PRIVATE
    -Wall
    -Wextra
    -Wno-unused-parameter
)

if(ANDROID)
    add_library(srdc_importer_jni SHARED
        "${PLATFORM_DIR}/importer/android_jni.c"
        "${MOD_DIR}/mod_jni.c"
    )
    target_link_libraries(srdc_importer_jni PRIVATE srdc_importer srdc_mods log)
    target_link_options(srdc_importer_jni PRIVATE -Wl,-z,max-page-size=16384)
    target_compile_options(srdc_importer_jni PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
    )
else()
    add_executable(srdc_import_cli
        "${PLATFORM_DIR}/importer/cli_main.c"
    )
    target_link_libraries(srdc_import_cli PRIVATE srdc_importer)
    target_compile_options(srdc_import_cli PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
    )
endif()
