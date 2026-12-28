cmake_minimum_required(VERSION 3.16)
project(helix-public C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(HELIX_ENGINE_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/.." CACHE PATH
    "Public headers of the Helix engine checkout")
if(NOT EXISTS "${HELIX_ENGINE_INCLUDE}/helix/fs/iasset_plugin.h")
    message(FATAL_ERROR "Helix SDK header not found: ${HELIX_ENGINE_INCLUDE}/helix/fs/iasset_plugin.h")
endif()

# Shipping modules land in the engine build, inside the game they belong to.
# Object files stay in this cmake build directory.
set(HELIX_ENGINE_BUILD "${CMAKE_CURRENT_SOURCE_DIR}/../../build" CACHE PATH
    "Engine build directory that receives shipping modules")

function(hx_deploy_module target game)
    cmake_parse_arguments(DEPLOY "GAME_ONLY" "" "" ${ARGN})
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${HELIX_ENGINE_BUILD}/${game}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:${target}>"
            "${HELIX_ENGINE_BUILD}/${game}/$<TARGET_FILE_NAME:${target}>"
        COMMENT "Deploy ${target} to ${game}")
    if(NOT DEPLOY_GAME_ONLY)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:${target}>"
                "${HELIX_ENGINE_BUILD}/$<TARGET_FILE_NAME:${target}>"
            COMMENT "Deploy ${target} to root")
    endif()
endfunction()

set(HXFS_WAD_SOURCES
    src/wad/wad_file.c
    src/wad/hxfs_wad.c)

add_library(hxfs_wad SHARED ${HXFS_WAD_SOURCES})
target_include_directories(hxfs_wad PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/wad")
set_target_properties(hxfs_wad PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_wad"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(WIN32)
    target_compile_definitions(hxfs_wad PRIVATE HXFS_WAD_EXPORTS)
endif()

add_executable(hxfs_wad_test
    tests/wad_test.c
    ${HXFS_WAD_SOURCES})
target_include_directories(hxfs_wad_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/wad")

set(HXFS_PAK_SOURCES
    src/pak/pak_file.c
    src/pak/hxfs_pak.c)

add_library(hxfs_pak SHARED ${HXFS_PAK_SOURCES})
target_include_directories(hxfs_pak PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pak")
set_target_properties(hxfs_pak PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_pak"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(WIN32)
    target_compile_definitions(hxfs_pak PRIVATE HXFS_PAK_EXPORTS)
endif()

add_executable(hxfs_pak_test
    tests/pak_test.c
    ${HXFS_PAK_SOURCES})
target_include_directories(hxfs_pak_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pak")

if(NOT ZLIB_ROOT)
    get_filename_component(_hx_cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
    get_filename_component(_hx_sysroot "${_hx_cc_dir}" DIRECTORY)
    if(EXISTS "${_hx_sysroot}/include/zlib.h")
        set(ZLIB_ROOT "${_hx_sysroot}")
    endif()
endif()
find_package(ZLIB REQUIRED)
if(WIN32)
    find_library(ZLIB_STATIC_LIB NAMES libz.a zlibstatic PATHS "${_hx_sysroot}/lib")
endif()

set(HXFS_ZIP_CORE src/zip/zip_file.c)

set(HXFS_PK3_SOURCES
    ${HXFS_ZIP_CORE}
    src/pk3/hxfs_pk3.c)

add_library(hxfs_pk3 SHARED ${HXFS_PK3_SOURCES})
target_include_directories(hxfs_pk3 PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip")
target_link_libraries(hxfs_pk3 PRIVATE ZLIB::ZLIB)
set_target_properties(hxfs_pk3 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_pk3"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(WIN32)
    target_compile_definitions(hxfs_pk3 PRIVATE HXFS_PK3_EXPORTS)
endif()

add_executable(hxfs_pk3_test
    tests/pk3_test.c
    ${HXFS_PK3_SOURCES})
target_include_directories(hxfs_pk3_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pk3")
target_link_libraries(hxfs_pk3_test PRIVATE ZLIB::ZLIB)

set(HXFS_PK4_SOURCES
    ${HXFS_ZIP_CORE}
    src/pk4/hxfs_pk4.c)

add_library(hxfs_pk4 SHARED ${HXFS_PK4_SOURCES})
target_include_directories(hxfs_pk4 PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip")
target_link_libraries(hxfs_pk4 PRIVATE ZLIB::ZLIB)
set_target_properties(hxfs_pk4 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_pk4"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(WIN32)
    target_compile_definitions(hxfs_pk4 PRIVATE HXFS_PK4_EXPORTS)
endif()

add_executable(hxfs_pk4_test
    tests/pk4_test.c
    ${HXFS_PK4_SOURCES})
target_include_directories(hxfs_pk4_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip")
target_link_libraries(hxfs_pk4_test PRIVATE ZLIB::ZLIB)

set(HXFS_IWD_SOURCES
    ${HXFS_ZIP_CORE}
    src/iwd/hxfs_iwd.c)

add_library(hxfs_iwd SHARED ${HXFS_IWD_SOURCES})
target_include_directories(hxfs_iwd PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip")
target_link_libraries(hxfs_iwd PRIVATE ZLIB::ZLIB)
set_target_properties(hxfs_iwd PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_iwd"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(WIN32)
    target_compile_definitions(hxfs_iwd PRIVATE HXFS_IWD_EXPORTS)
endif()

add_executable(hxfs_iwd_test
    tests/iwd_test.c
    ${HXFS_IWD_SOURCES})
target_include_directories(hxfs_iwd_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip")
target_link_libraries(hxfs_iwd_test PRIVATE ZLIB::ZLIB)

set(HXFS_COD4_SOURCES
    src/common/hxfs_cache.c
    src/cod4/cod4_settings.c
    src/cod4/cod4_console.c
    src/cod4/cod4_iwi_wavelet.c
    ${HXFS_ZIP_CORE}
    src/ff/ff_file.c
    src/cod4/cod4_bsp.c
    src/cod4/cod4_ffmap.c
    src/cod4/hxfs_cod4.c)

add_library(hxfs_cod4 SHARED ${HXFS_COD4_SOURCES} src/cod4/cod4_handshake.c)
target_include_directories(hxfs_cod4 PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ff")
if(WIN32 AND ZLIB_STATIC_LIB)
    target_include_directories(hxfs_cod4 PRIVATE ${ZLIB_INCLUDE_DIRS})
    target_link_libraries(hxfs_cod4 PRIVATE "${ZLIB_STATIC_LIB}")
else()
    target_link_libraries(hxfs_cod4 PRIVATE ZLIB::ZLIB)
endif()
set_target_properties(hxfs_cod4 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_cod4"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(WIN32)
    target_compile_definitions(hxfs_cod4 PRIVATE HXFS_COD4_EXPORTS)
endif()
hx_deploy_module(hxfs_cod4 cod4)
set_property(TARGET hxfs_cod4 APPEND PROPERTY LINK_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4/gameinfo.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4/ui_mp/menus.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4/ui_mp/ingame.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4/ui/hud.hxmenu"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4/ui/pause.hxmenu")
add_custom_command(TARGET hxfs_cod4 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4/gameinfo.txt"
        "${HELIX_ENGINE_BUILD}/cod4/gameinfo.txt"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${HELIX_ENGINE_BUILD}/cod4/ui_mp"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4/ui_mp/menus.txt"
        "${HELIX_ENGINE_BUILD}/cod4/ui_mp/menus.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4/ui_mp/ingame.txt"
        "${HELIX_ENGINE_BUILD}/cod4/ui_mp/ingame.txt"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${HELIX_ENGINE_BUILD}/cod4/ui"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4/ui/hud.hxmenu"
        "${HELIX_ENGINE_BUILD}/cod4/ui/hud.hxmenu"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4/ui/pause.hxmenu"
        "${HELIX_ENGINE_BUILD}/cod4/ui/pause.hxmenu")

add_executable(hxfs_cod4_test
    tests/cod4_plugin_test.c
    ${HXFS_COD4_SOURCES})
target_include_directories(hxfs_cod4_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ff")
target_link_libraries(hxfs_cod4_test PRIVATE ZLIB::ZLIB)
if(NOT WIN32)
    target_link_libraries(hxfs_cod4 PRIVATE m)
    target_link_libraries(hxfs_cod4_test PRIVATE m)
endif()
add_test(NAME hxfs_cod4_test COMMAND hxfs_cod4_test)

add_executable(cod4_settings_test tests/cod4_settings_test.c src/cod4/cod4_settings.c)
target_include_directories(cod4_settings_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4")
add_test(NAME cod4_settings_test COMMAND cod4_settings_test)

add_executable(cod4_console_test tests/cod4_console_test.c src/cod4/cod4_console.c src/cod4/cod4_settings.c)
target_include_directories(cod4_console_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4")
add_test(NAME cod4_console_test COMMAND cod4_console_test)

add_executable(iw_sound_test tests/iw_sound_test.c src/iw/sound.c)
target_include_directories(iw_sound_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod")
add_test(NAME iw_sound_test COMMAND iw_sound_test)

add_executable(iw_bsp_test tests/iw_bsp_test.c src/iw/bsp.c)
target_include_directories(iw_bsp_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME iw_bsp_test COMMAND iw_bsp_test)

add_executable(iw_shader_test tests/iw_shader_test.c src/iw/shader.c)
target_include_directories(iw_shader_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod")
add_test(NAME iw_shader_test COMMAND iw_shader_test)

add_executable(iw_xanim_test tests/iw_xanim_test.c src/iw/xanim.c)
target_include_directories(iw_xanim_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME iw_xanim_test COMMAND iw_xanim_test)

add_executable(iw_menu_test tests/iw_menu_test.c src/iw/menu.c)
target_include_directories(iw_menu_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME iw_menu_test COMMAND iw_menu_test)

set(HXFS_FF_SOURCES
    src/ff/ff_file.c
    src/ff/hxfs_ff.c)

add_library(hxfs_ff SHARED ${HXFS_FF_SOURCES})
target_include_directories(hxfs_ff PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ff")
target_link_libraries(hxfs_ff PRIVATE ZLIB::ZLIB)
set_target_properties(hxfs_ff PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_ff"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(WIN32)
    target_compile_definitions(hxfs_ff PRIVATE HXFS_FF_EXPORTS)
endif()

add_executable(hxfs_ff_test
    tests/ff_test.c
    ${HXFS_FF_SOURCES})
target_include_directories(hxfs_ff_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ff")
target_link_libraries(hxfs_ff_test PRIVATE ZLIB::ZLIB)

enable_testing()
add_test(NAME hxfs_wad_test COMMAND hxfs_wad_test)
add_test(NAME hxfs_pak_test COMMAND hxfs_pak_test)
add_test(NAME hxfs_pk3_test COMMAND hxfs_pk3_test)
add_test(NAME hxfs_pk4_test COMMAND hxfs_pk4_test)
add_test(NAME hxfs_iwd_test COMMAND hxfs_iwd_test)
add_test(NAME hxfs_ff_test COMMAND hxfs_ff_test)

# Modular CoD plugin. The game loads hxfs_cod.dll.
set(HXFS_COD_SOURCES
    src/cod/archive/archive.c
    src/iw/bsp.c
    src/cod/bsp/read.c
    src/cod/bsp/names.c
    src/cod/bsp/helix.c
    src/cod/xmodel/read.c
    src/cod/xmodel/helix.c
    src/iw/xanim.c
    src/cod/xanim/read.c
    src/cod/xanim/helix.c
    src/iw/sound.c
    src/cod/sound/helix.c
    src/iw/menu.c
    src/cod/ui/read.c
    src/cod/ui/helix.c
    src/cod/gsc/read.c
    src/cod/gsc/helix.c
    src/cod/gsc/vm.c
    src/cod/gsc/compile.c
    src/cod/gsc/frontend.c
    src/iw/shader.c
    src/cod/shader/read.c
    src/cod/shader/helix.c
    src/common/hxfs_cache.c
    src/cod/cache.c
    src/cod/savegame.c
    src/cod/bot/cod_nav.c
    src/cod/plugin.c)

add_library(hxfs_cod SHARED ${HXFS_COD_SOURCES})
target_include_directories(hxfs_cod PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod")
if(WIN32 AND ZLIB_STATIC_LIB)
    target_link_libraries(hxfs_cod PRIVATE "${ZLIB_STATIC_LIB}")
    target_link_options(hxfs_cod PRIVATE "-static-libgcc")
else()
    target_link_libraries(hxfs_cod PRIVATE ZLIB::ZLIB)
endif()
set_target_properties(hxfs_cod PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_cod"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(WIN32)
    target_compile_definitions(hxfs_cod PRIVATE HXFS_COD_EXPORTS)
endif()
hx_deploy_module(hxfs_cod hxcod GAME_ONLY)
set(HX_COD_CONTENT "${HELIX_ENGINE_INCLUDE}/../hxcod")
if(EXISTS "${HX_COD_CONTENT}/gameinfo.txt")
    set_property(TARGET hxfs_cod APPEND PROPERTY LINK_DEPENDS "${HX_COD_CONTENT}/gameinfo.txt")
    foreach(menu IN ITEMS scoreboard.menu weapon_switch.menu)
        if(EXISTS "${HX_COD_CONTENT}/ui/${menu}")
            set_property(TARGET hxfs_cod APPEND PROPERTY LINK_DEPENDS "${HX_COD_CONTENT}/ui/${menu}")
        endif()
    endforeach()
    add_custom_command(TARGET hxfs_cod POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${HX_COD_CONTENT}/gameinfo.txt" "${HELIX_ENGINE_BUILD}/hxcod/gameinfo.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${HX_COD_CONTENT}/ui" "${HELIX_ENGINE_BUILD}/hxcod/ui"
        VERBATIM)
endif()

add_executable(hxfs_cod_test
    tests/hxfs_cod_test.c
    tests/cod_test_archives.c
    ${HXFS_ZIP_CORE}
    ${HXFS_COD_SOURCES})
target_compile_definitions(hxfs_cod_test PRIVATE HXFS_COD_TEST_ARCHIVES)
target_include_directories(hxfs_cod_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod")
target_link_libraries(hxfs_cod_test PRIVATE ZLIB::ZLIB)
add_test(NAME hxfs_cod_test COMMAND hxfs_cod_test)

# CoD GSC server module. The language stays here; the engine only receives the hooks.
add_library(cod_sgame SHARED
    src/cod/anim/playeranim.c
    src/cod/footsteps.c
    src/cod/anim/runtime.c
    src/cod/anim/notes.c
    src/cod/anim/controls.c
    src/cod/gsc/vm.c
    src/cod/gsc/compile.c
    src/cod/gsc/frontend.c
    src/cod/bot/cod_nav.c
    src/cod/bot/zbot.c
    src/cod/bot/hxbot_adapter.c
    src/cod/savegame.c
    src/cod/sgame.c)
target_include_directories(cod_sgame PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod"
    "${HELIX_ENGINE_INCLUDE}")

set_target_properties(cod_sgame PROPERTIES
    PREFIX ""
    OUTPUT_NAME "cod_sgame"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(WIN32)
    target_compile_definitions(cod_sgame PRIVATE)
endif()
hx_deploy_module(cod_sgame hxcod GAME_ONLY)

# Modular CoD1 Singleplayer plugin & server module (shared codebase, COD_SINGLEPLAYER=1).
add_library(hxfs_cod_sp SHARED ${HXFS_COD_SOURCES})
target_compile_definitions(hxfs_cod_sp PRIVATE COD_SINGLEPLAYER=1)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(hxfs_cod_sp PRIVATE _GNU_SOURCE)
    target_link_libraries(hxfs_cod_sp PRIVATE ${CMAKE_DL_LIBS})
endif()
target_include_directories(hxfs_cod_sp PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod")
if(WIN32 AND ZLIB_STATIC_LIB)
    target_link_libraries(hxfs_cod_sp PRIVATE "${ZLIB_STATIC_LIB}")
    target_link_options(hxfs_cod_sp PRIVATE "-static-libgcc")
else()
    target_link_libraries(hxfs_cod_sp PRIVATE ZLIB::ZLIB)
endif()
set_target_properties(hxfs_cod_sp PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_cod_sp"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(WIN32)
    target_compile_definitions(hxfs_cod_sp PRIVATE HXFS_COD_EXPORTS)
endif()
hx_deploy_module(hxfs_cod_sp hxcod_sp GAME_ONLY)
set(HX_COD_SP_CONTENT "${CMAKE_CURRENT_SOURCE_DIR}/hxcod_sp")
file(GLOB HX_COD_SP_MENUS CONFIGURE_DEPENDS "${HX_COD_SP_CONTENT}/ui/*")
set_property(TARGET hxfs_cod_sp APPEND PROPERTY LINK_DEPENDS
    "${HX_COD_SP_CONTENT}/gameinfo.txt" ${HX_COD_SP_MENUS})
add_custom_command(TARGET hxfs_cod_sp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${HX_COD_SP_CONTENT}/gameinfo.txt" "${HELIX_ENGINE_BUILD}/hxcod_sp/gameinfo.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${HX_COD_SP_CONTENT}/ui" "${HELIX_ENGINE_BUILD}/hxcod_sp/ui"
    VERBATIM)

add_library(cod_sgame_sp SHARED
    src/cod/anim/playeranim.c
    src/cod/footsteps.c
    src/cod/anim/runtime.c
    src/cod/anim/notes.c
    src/cod/anim/controls.c
    src/cod/gsc/vm.c
    src/cod/gsc/compile.c
    src/cod/gsc/frontend.c
    src/cod/bot/cod_nav.c
    src/cod/bot/zbot.c
    src/cod/bot/hxbot_adapter.c
    src/cod/savegame.c
    src/cod/sgame.c)
target_compile_definitions(cod_sgame_sp PRIVATE COD_SINGLEPLAYER=1)
target_include_directories(cod_sgame_sp PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod"
    "${HELIX_ENGINE_INCLUDE}")
set_target_properties(cod_sgame_sp PROPERTIES
    PREFIX ""
    OUTPUT_NAME "cod_sgame_sp"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
hx_deploy_module(cod_sgame_sp hxcod_sp GAME_ONLY)

# Modular True Combat (ET 2.60b) plugin: hxfs_tc.dll
set(HXFS_TC_SOURCES
    ${HXFS_ZIP_CORE}
    src/tc/archive/archive.c
    src/tc/bsp/read.c
    src/tc/bsp/names.c
    src/tc/bsp/helix.c
    src/common/hxfs_cache.c
    src/tc/cache.c
    src/tc/plugin.c)

add_library(hxfs_tc SHARED ${HXFS_TC_SOURCES})
target_include_directories(hxfs_tc PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/tc")
if(WIN32 AND ZLIB_STATIC_LIB)
    target_link_libraries(hxfs_tc PRIVATE "${ZLIB_STATIC_LIB}")
    target_link_options(hxfs_tc PRIVATE "-static-libgcc")
else()
    target_link_libraries(hxfs_tc PRIVATE ZLIB::ZLIB)
endif()
set_target_properties(hxfs_tc PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_tc"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(WIN32)
    target_compile_definitions(hxfs_tc PRIVATE HXFS_TC_EXPORTS)
endif()
hx_deploy_module(hxfs_tc hxtc)
set(HX_TC_GAMEINFO "${HELIX_ENGINE_INCLUDE}/../hxtc/gameinfo.txt")
if(EXISTS "${HX_TC_GAMEINFO}")
    set_property(TARGET hxfs_tc APPEND PROPERTY LINK_DEPENDS "${HX_TC_GAMEINFO}")
    add_custom_command(TARGET hxfs_tc POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${HX_TC_GAMEINFO}" "${HELIX_ENGINE_BUILD}/hxtc/gameinfo.txt"
        VERBATIM)
endif()

add_executable(hxfs_tc_test
    tests/hxfs_tc_test.c
    ${HXFS_TC_SOURCES})
target_include_directories(hxfs_tc_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zip"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/tc")
target_link_libraries(hxfs_tc_test PRIVATE ZLIB::ZLIB)
add_test(NAME hxfs_tc_test COMMAND hxfs_tc_test)


# SDK-to-GSC lifecycle and host callback integration.
add_executable(cod_sgame_test tests/cod_sgame_test.c src/cod/bot/zbot.c src/cod/bot/cod_nav.c src/cod/bot/hxbot_adapter.c)

target_include_directories(cod_sgame_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod"
    "${HELIX_ENGINE_INCLUDE}")
target_link_libraries(cod_sgame_test PRIVATE cod_sgame)

add_test(NAME cod_sgame_test COMMAND cod_sgame_test)
add_test(NAME cod_sgame_linked_test COMMAND cod_sgame_test)
set_tests_properties(cod_sgame_linked_test PROPERTIES ENVIRONMENT "GSC_TEST_RUNTIME=linked")

add_executable(cod_sp_endpoints_test tests/cod_sp_endpoints_test.c)
target_include_directories(cod_sp_endpoints_test PRIVATE "${HELIX_ENGINE_INCLUDE}")
target_link_libraries(cod_sp_endpoints_test PRIVATE cod_sgame_sp)
add_test(NAME cod_sp_endpoints_test COMMAND cod_sp_endpoints_test)

add_executable(cod_sp_savegame_test tests/cod_sp_savegame_test.c
    src/cod/savegame.c src/cod/gsc/vm.c src/cod/gsc/compile.c src/cod/gsc/frontend.c)
target_include_directories(cod_sp_savegame_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod"
    "${HELIX_ENGINE_INCLUDE}")
target_link_libraries(cod_sp_savegame_test PRIVATE cod_sgame_sp)
if(UNIX)
    target_link_libraries(cod_sp_savegame_test PRIVATE m)
endif()
add_test(NAME cod_sp_savegame_test COMMAND cod_sp_savegame_test)

add_executable(gsc_frontend_test tests/gsc_frontend_test.c
    src/cod/gsc/frontend.c src/cod/gsc/compile.c src/cod/gsc/vm.c)
target_include_directories(gsc_frontend_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/cod")
add_test(NAME gsc_frontend_test COMMAND gsc_frontend_test)

# Opt-in closed-link profile; the shipping cod_sgame retains its current path.
add_executable(gsc_linked_test tests/gsc_linked_test.c
    src/cod/gsc/frontend.c src/cod/gsc/compile.c src/cod/gsc/vm.c)
target_include_directories(gsc_linked_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/cod")
add_test(NAME gsc_linked_test COMMAND gsc_linked_test)
if(UNIX)
    target_link_libraries(gsc_linked_test PRIVATE m)
endif()

if(UNIX)
    target_link_libraries(hxfs_cod PRIVATE m)
    target_link_libraries(hxfs_cod_sp PRIVATE m)
    target_link_libraries(hxfs_cod_test PRIVATE m)
    target_link_libraries(cod_sgame PRIVATE m)
    target_link_libraries(cod_sgame_sp PRIVATE m)
    target_link_libraries(cod_sgame_test PRIVATE m)
    target_link_libraries(gsc_frontend_test PRIVATE m)
    target_link_libraries(hxfs_tc PRIVATE m)
    target_link_libraries(hxfs_tc_test PRIVATE m)
endif()


add_executable(cod_anim_test tests/cod_anim_test.c src/cod/anim/playeranim.c src/cod/anim/notes.c src/cod/anim/controls.c)
target_include_directories(cod_anim_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/cod" "${HELIX_ENGINE_INCLUDE}")
add_test(NAME cod_anim_test COMMAND cod_anim_test)

if(UNIX)
    target_link_libraries(cod_anim_test PRIVATE m)
endif()

add_executable(cod4_handshake_test tests/cod4_handshake_test.c src/cod4/cod4_handshake.c)
target_include_directories(cod4_handshake_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4")
add_test(NAME cod4_handshake_test COMMAND cod4_handshake_test)

set(COD4_NET_ADAPTER_CORE
    src/cod4/cod4_net_codec.c
    src/cod4/cod4_net_proto.c
    src/cod4/cod4_net_adapter.c)

add_executable(cod4_net_adapter
    ${COD4_NET_ADAPTER_CORE}
    src/cod4/cod4_net_adapter_main.c)
target_include_directories(cod4_net_adapter PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4")
if(WIN32)
    target_link_libraries(cod4_net_adapter PRIVATE ws2_32)
else()
    target_link_libraries(cod4_net_adapter PRIVATE m)
endif()
hx_deploy_module(cod4_net_adapter cod4)

add_executable(cod4_net_adapter_test
    tests/cod4_net_adapter_test.c
    ${COD4_NET_ADAPTER_CORE})
target_include_directories(cod4_net_adapter_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4")
if(NOT WIN32)
    target_link_libraries(cod4_net_adapter_test PRIVATE m)
endif()
add_test(NAME cod4_net_adapter_test COMMAND cod4_net_adapter_test)

# CoD4 server and client game modules (separate DLLs per Helix ABI)
add_library(cod4_sgame SHARED
    src/cod4/cod4_sgame.c
    src/cod/gsc/frontend.c
    src/cod/gsc/compile.c
    src/cod/gsc/vm.c)
target_include_directories(cod4_sgame PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4")
set_target_properties(cod4_sgame PROPERTIES
    PREFIX ""
    OUTPUT_NAME "cod4_sgame"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(NOT WIN32)
    target_link_libraries(cod4_sgame PRIVATE m)
endif()
hx_deploy_module(cod4_sgame cod4 GAME_ONLY)

add_executable(cod4_sgame_test
    tests/cod4_sgame_test.c
    src/cod4/cod4_sgame.c
    src/cod/gsc/frontend.c
    src/cod/gsc/compile.c
    src/cod/gsc/vm.c)
target_include_directories(cod4_sgame_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4")
if(NOT WIN32)
    target_link_libraries(cod4_sgame_test PRIVATE m)
endif()
add_test(NAME cod4_sgame_test COMMAND cod4_sgame_test)

add_library(cod4_cgame SHARED src/cod4/cod4_cgame.c)
target_include_directories(cod4_cgame PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4")
set_target_properties(cod4_cgame PROPERTIES
    PREFIX ""
    OUTPUT_NAME "cod4_cgame"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
hx_deploy_module(cod4_cgame cod4 GAME_ONLY)

add_executable(cod4_cgame_test
    tests/cod4_cgame_test.c
    src/cod4/cod4_cgame.c)
target_include_directories(cod4_cgame_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4")
add_test(NAME cod4_cgame_test COMMAND cod4_cgame_test)

add_executable(cod_footsteps_test tests/cod_footsteps_test.c src/cod/footsteps.c)
target_include_directories(cod_footsteps_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/cod" "${HELIX_ENGINE_INCLUDE}")
add_test(NAME cod_footsteps_test COMMAND cod_footsteps_test)
if(UNIX)
    target_link_libraries(cod_footsteps_test PRIVATE m)
endif()

# Internal FF conversion regressions use synthetic buffers, without retail assets.
add_executable(cod4_ffmap_regression_test tests/cod4_ffmap_regression_test.c)
target_link_libraries(cod4_ffmap_regression_test PRIVATE ZLIB::ZLIB)
if(NOT WIN32)
    target_link_libraries(cod4_ffmap_regression_test PRIVATE m)
endif()
add_test(NAME cod4_ffmap_regression_test COMMAND cod4_ffmap_regression_test)

add_executable(cod4_iwi_wavelet_test tests/cod4_iwi_wavelet_test.c src/cod4/cod4_iwi_wavelet.c)
target_include_directories(cod4_iwi_wavelet_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/cod4")
add_test(NAME cod4_iwi_wavelet_test COMMAND cod4_iwi_wavelet_test)

# Optional developer probe; retail assets are supplied by the user, never bundled.
add_executable(cod4_gsc_probe tests/cod4_gsc_probe.c ${HXFS_COD4_SOURCES}
    src/cod/gsc/frontend.c src/cod/gsc/compile.c src/cod/gsc/vm.c)
target_include_directories(cod4_gsc_probe PRIVATE ${HELIX_ENGINE_INCLUDE} src/zip src/ff src/cod)
target_link_libraries(cod4_gsc_probe PRIVATE ZLIB::ZLIB)
if(UNIX)
    target_link_libraries(cod4_gsc_probe PRIVATE m)
endif()

# -- Counter-Strike 1.6 (hxfs_cs16) -----------------------------------------
set(HXFS_CS16_SOURCES
    src/common/hxfs_cache.c
    src/cs16/plugin.c
    src/goldsrc/bsp.c
    src/goldsrc/mdl.c
    src/goldsrc/miptex.c
    src/goldsrc/pak_file.c
    src/goldsrc/sky.c
    src/goldsrc/spr.c
    src/goldsrc/walk.c
    src/goldsrc/wad_textures.c
    src/wad/wad_file.c)

add_library(hxfs_cs16 SHARED ${HXFS_CS16_SOURCES})
target_include_directories(hxfs_cs16 PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cs16"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/goldsrc"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/wad")
set_target_properties(hxfs_cs16 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_cs16"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(UNIX)
    target_link_libraries(hxfs_cs16 PRIVATE m)
endif()
hx_deploy_module(hxfs_cs16 cs16)

add_library(cs16_sgame SHARED
    src/cs16/sgame.c
    src/cs16/cs16_weapon.c
    src/goldsrc/gametype.c
    src/cod/bot/zbot.c
    src/cod/bot/hxbot_adapter.c
    src/cod/bot/cod_nav.c)
target_include_directories(cs16_sgame PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/goldsrc"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cs16")
set_target_properties(cs16_sgame PROPERTIES
    PREFIX ""
    OUTPUT_NAME "cs16_sgame"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(UNIX)
    target_link_libraries(cs16_sgame PRIVATE m)
endif()
hx_deploy_module(cs16_sgame cs16)

add_library(cs16_cgame SHARED src/cs16/cgame.c src/cs16/cs16_menu.c)
target_include_directories(cs16_cgame PRIVATE "${HELIX_ENGINE_INCLUDE}")
set_target_properties(cs16_cgame PROPERTIES PREFIX "" C_VISIBILITY_PRESET hidden)
hx_deploy_module(cs16_cgame cs16)

add_executable(cs16_plugin_test
    tests/cs16_plugin_test.c
    ${HXFS_CS16_SOURCES})
target_include_directories(cs16_plugin_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cs16"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/goldsrc"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/wad")
if(UNIX)
    target_link_libraries(cs16_plugin_test PRIVATE m)
endif()
add_test(NAME cs16_plugin_test COMMAND cs16_plugin_test)

add_executable(goldsrc_test
    tests/goldsrc_test.c
    src/goldsrc/bsp.c
    src/goldsrc/mdl.c
    src/goldsrc/miptex.c
    src/goldsrc/pak_file.c
    src/goldsrc/sky.c
    src/goldsrc/spr.c
    src/goldsrc/walk.c)
target_include_directories(goldsrc_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/goldsrc")
if(UNIX)
    target_link_libraries(goldsrc_test PRIVATE m)
endif()
add_test(NAME goldsrc_test COMMAND goldsrc_test)

add_executable(goldsrc_mdl_test
    tests/goldsrc_mdl_test.c
    src/goldsrc/mdl.c)
target_include_directories(goldsrc_mdl_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/goldsrc")
if(UNIX)
    target_link_libraries(goldsrc_mdl_test PRIVATE m)
endif()
add_test(NAME goldsrc_mdl_test COMMAND goldsrc_mdl_test)

add_executable(cs16_buy_test
    tests/cs16_buy_test.c
    src/cs16/cs16_weapon.c
    src/cs16/cs16_menu.c)
target_include_directories(cs16_buy_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cs16")
if(UNIX)
    target_link_libraries(cs16_buy_test PRIVATE m)
endif()
add_test(NAME cs16_buy_test COMMAND cs16_buy_test)

add_executable(cs16_gametype_test
    tests/cs16_gametype_test.c
    src/goldsrc/gametype.c)
target_include_directories(cs16_gametype_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/goldsrc")
if(UNIX)
    target_link_libraries(cs16_gametype_test PRIVATE m)
endif()
add_test(NAME cs16_gametype_test COMMAND cs16_gametype_test)

add_executable(cs16_sgame_test
    tests/cs16_sgame_test.c
    src/cs16/sgame.c
    src/cs16/cs16_weapon.c
    src/goldsrc/gametype.c
    src/cod/bot/zbot.c
    src/cod/bot/hxbot_adapter.c
    src/cod/bot/cod_nav.c)
target_include_directories(cs16_sgame_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cod"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/goldsrc"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cs16")
if(UNIX)
    target_link_libraries(cs16_sgame_test PRIVATE m)
endif()
add_test(NAME cs16_sgame_test COMMAND cs16_sgame_test)
foreach(bot_target IN ITEMS cod_sgame cod_sgame_sp cod_sgame_test cs16_sgame cs16_sgame_test)
    target_link_libraries(${bot_target} PRIVATE ${CMAKE_DL_LIBS})
endforeach()

add_executable(cs16_pack_setup_test
    tests/cs16_pack_setup_test.c
    src/cs16/cs16_pack.c)
target_include_directories(cs16_pack_setup_test PRIVATE
    "${HELIX_ENGINE_INCLUDE}")
add_test(NAME cs16_pack_setup_test COMMAND cs16_pack_setup_test)

add_library(cs16_pack SHARED
    src/cs16/cs16_pack.c)
target_include_directories(cs16_pack PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/cs16")
set_target_properties(cs16_pack PROPERTIES
    PREFIX ""
    OUTPUT_NAME "cs16_pack"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(UNIX)
    target_link_libraries(cs16_pack PRIVATE m)
endif()
hx_deploy_module(cs16_pack cs16)

# -- DOOM + DOOM II (hxfs_doom + doom_sgame) --------------------------------
set(HXFS_DOOM_SOURCES
    src/common/hxfs_cache.c
    src/doom/plugin.c
    src/doom/doom_wad.c
    src/wad/wad_file.c
    src/doom/doom_map.c
    src/doom/doom_tex.c)

add_library(hxfs_doom SHARED ${HXFS_DOOM_SOURCES})
target_include_directories(hxfs_doom PRIVATE
    "${HELIX_ENGINE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/doom")
set_target_properties(hxfs_doom PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hxfs_doom"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(UNIX)
    target_link_libraries(hxfs_doom PRIVATE m)
endif()
hx_deploy_module(hxfs_doom doom)
add_custom_command(TARGET hxfs_doom POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/doom/gameinfo.txt"
        "${HELIX_ENGINE_BUILD}/doom/gameinfo.txt"
    VERBATIM)

add_library(doom_sgame SHARED src/doom/sgame.c)
target_include_directories(doom_sgame PRIVATE "${HELIX_ENGINE_INCLUDE}")
set_target_properties(doom_sgame PROPERTIES
    PREFIX ""
    OUTPUT_NAME "doom_sgame"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(UNIX)
    target_link_libraries(doom_sgame PRIVATE m)
endif()
hx_deploy_module(doom_sgame doom)

# -- Half-Life 1 (hl1_pack + hl1_sgame) -------------------------------------
add_library(hl1_pack SHARED
    src/common/hxfs_cache.c
    src/hl1/pack.c
    src/goldsrc/bsp.c
    src/goldsrc/miptex.c
    src/goldsrc/pak_file.c
    src/goldsrc/sky.c
    src/goldsrc/walk.c)
target_include_directories(hl1_pack PRIVATE "${HELIX_ENGINE_INCLUDE}" src)
set_target_properties(hl1_pack PROPERTIES PREFIX "" C_VISIBILITY_PRESET hidden)
if(UNIX)
    target_link_libraries(hl1_pack PRIVATE m)
endif()
hx_deploy_module(hl1_pack hl1)
add_custom_command(TARGET hl1_pack POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/src/hl1/gameinfo.txt"
        "${HELIX_ENGINE_BUILD}/hl1/gameinfo.txt"
    VERBATIM)

add_library(hl1_sgame SHARED src/hl1/sgame.c)
target_include_directories(hl1_sgame PRIVATE "${HELIX_ENGINE_INCLUDE}")
set_target_properties(hl1_sgame PROPERTIES
    PREFIX ""
    OUTPUT_NAME "hl1_sgame"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(UNIX)
    target_link_libraries(hl1_sgame PRIVATE m)
endif()
hx_deploy_module(hl1_sgame hl1)

# Shared tamper-resistant subgame cache unit test
add_executable(hxfs_cache_test
    tests/hxfs_cache_test.c
    src/common/hxfs_cache.c)
target_include_directories(hxfs_cache_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src/common")
add_test(NAME hxfs_cache_test COMMAND hxfs_cache_test)

# Offline SP source inspection. No retail data is linked or installed.
add_executable(gsc_sp_probe EXCLUDE_FROM_ALL tests/gsc_sp_probe.c
    src/cod/gsc/frontend.c src/cod/gsc/compile.c src/cod/gsc/vm.c)
target_compile_definitions(gsc_sp_probe PRIVATE COD_SINGLEPLAYER=1 GSC_OFFLINE_PROBE=1)
target_include_directories(gsc_sp_probe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/cod")
if(UNIX)
    target_link_libraries(gsc_sp_probe PRIVATE m)
endif()
