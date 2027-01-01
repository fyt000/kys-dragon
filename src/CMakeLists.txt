cmake_minimum_required(VERSION 3.20)
option(KYS_BUILD_GUI "Build the SDL game frontend" ON)
option(BUILD_TESTING "Build native test suites" ON)
option(KYS_INTEGRATION_TESTS "Include integration tests that require local Dragon archives" OFF)
if(KYS_BUILD_GUI)
    list(APPEND VCPKG_MANIFEST_FEATURES gui)
endif()
if(BUILD_TESTING)
    list(APPEND VCPKG_MANIFEST_FEATURES tests)
endif()
project(kys_dragon VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(ANDROID)
    # Gradle supplies the NDK toolchain. Resolve target packages from the
    # matching vcpkg installation, never from the host.
    list(PREPEND CMAKE_FIND_ROOT_PATH "${ANDROID_DEPS_DIR}")
    list(PREPEND CMAKE_PREFIX_PATH "${ANDROID_DEPS_DIR}")
    set(CMAKE_FIND_PACKAGE_PREFER_CONFIG ON)
endif()

if(EMSCRIPTEN AND WASM_DEPS_DIR)
    option(KYS_WEB_THREADS "Schedule raster jobs on Emscripten pthread workers" OFF)
    option(KYS_WEB_DEVELOPMENT "Optimize web rebuild time" OFF)
    set(KYS_WEB_OUTPUT "${CMAKE_BINARY_DIR}/engine" CACHE PATH "Web engine build products")
    if(KYS_WEB_THREADS)
        add_compile_options(-pthread)
    endif()
    list(PREPEND CMAKE_PREFIX_PATH "${WASM_DEPS_DIR}")
    list(PREPEND CMAKE_FIND_ROOT_PATH "${WASM_DEPS_DIR}")
    # Use the prebuilt dependency exports, including WebP's static targets.
    set(CMAKE_FIND_PACKAGE_PREFER_CONFIG ON)
    set(SDL3_DIR "${WASM_DEPS_DIR}/share/sdl3")
endif()

# --- mlcc 辅助库 (filefunc / PotConv / strfunc / INIReader 等) ---
if(NOT DEFINED MLCC_DIR)
    if(DEFINED ENV{MLCC_DIR})
        set(MLCC_DIR "$ENV{MLCC_DIR}")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../mlcc/filefunc.cpp")
        set(MLCC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../mlcc")
    else()
        message(FATAL_ERROR "Cannot find mlcc. Set -DMLCC_DIR=<path> or clone https://github.com/scarsty/mlcc")
    endif()
endif()

file(TO_CMAKE_PATH "${MLCC_DIR}" MLCC_DIR)
message(STATUS "Using mlcc from: ${MLCC_DIR}")

set(KYS_MAP_EFFECTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../kys-map-effects")
if(NOT EXISTS "${KYS_MAP_EFFECTS_DIR}/include/kys/map_effects/geometry.hpp")
    message(FATAL_ERROR "Missing kys-map-effects. Run git submodule update --init --recursive or ./bootstrap.ps1")
endif()

# --- 源文件 ---
add_library(kys_backend STATIC
    kys_backend.cpp
    kys_character.cpp
    kys_continuation.cpp
    kys_presentation.cpp
    kys_game.cpp
    kys_random.cpp
    kys_campaign.cpp
    kys_exploration.cpp
    kys_queries.cpp
    kys_observation.cpp
    kys_save.cpp
    kys_save_slots.cpp
    kys_packed_save.cpp
    kys_text.cpp
    kys_content_io.cpp
    kys_script.cpp
    kys_script_extended.cpp
    kys_event.cpp
    kys_battle.cpp
    kys_battle_control.cpp
    kys_rules.cpp
    mods/mod.cpp
    mods/dragon.cpp
    rules/dragon_dos12.cpp
    "${MLCC_DIR}/filefunc.cpp"
    "${MLCC_DIR}/PotConv.cpp"
    "${MLCC_DIR}/SimpleCC.cpp"
    "${MLCC_DIR}/strfunc.cpp"
)

# --- 依赖库查找 ---
if(EMSCRIPTEN)
    if(NOT EXISTS "${WASM_ICONV_DIR}/lib/libiconv.a")
        message(FATAL_ERROR "GNU libiconv is required for Big5 encoding; build with web/build.ps1")
    endif()
    set(Iconv_IS_BUILT_IN FALSE CACHE BOOL "Use GNU libiconv for Big5 output" FORCE)
    set(Iconv_INCLUDE_DIR "${WASM_ICONV_DIR}/include" CACHE PATH "GNU libiconv headers" FORCE)
    set(Iconv_LIBRARY "${WASM_ICONV_DIR}/lib/libiconv.a" CACHE FILEPATH "GNU libiconv" FORCE)
endif()
find_package(Iconv REQUIRED)

# Share the exact Dragon signatures with the offline art tools. No CSV
# reader or copy of the authoring files is needed at runtime.
function(dragon_table target name)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/../tools/hd/${name}.csv")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(STRINGS "${source}" rows)
    list(REMOVE_AT rows 0)
    list(TRANSFORM rows REPLACE "^(.+)$" "{\\1},")
    list(JOIN rows "\n" entries)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${name}.inc" CONTENT "${entries}\n")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endfunction()
dragon_table(kys_backend dragon_portraits)

target_include_directories(kys_backend PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${KYS_MAP_EFFECTS_DIR}/include"
    "${MLCC_DIR}"
)

target_link_libraries(kys_backend PUBLIC
    Iconv::Iconv
)

if(MSVC)
    target_compile_options(kys_backend PUBLIC /utf-8)
endif()

option(KYS_BUILD_MCP "Build the native CLI, replay verifier and stdio MCP frontend" ON)
option(KYS_BUILD_UI_DEMO "Build the standalone coroutine UI example" OFF)
if(KYS_BUILD_GUI OR KYS_BUILD_MCP)
    find_package(glaze CONFIG REQUIRED)
endif()
if(KYS_BUILD_GUI)
    find_package(asio CONFIG REQUIRED)
    find_package(SDL3 REQUIRED)
    find_package(SDL3_image CONFIG REQUIRED)
    find_package(SDL3_ttf REQUIRED)
    find_package(SDL3_mixer REQUIRED)
    add_subdirectory("${KYS_MAP_EFFECTS_DIR}" kys-map-effects)
    add_library(kys_ui STATIC kys_ui.cpp)
    target_link_libraries(kys_ui PUBLIC asio::asio SDL3::SDL3)
    target_include_directories(kys_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
    if(WIN32)
        target_compile_definitions(kys_ui PUBLIC _WIN32_WINNT=0x0601)
    endif()
    if(EMSCRIPTEN)
        # SDL's app callbacks drive the browser's single UI executor.
        target_compile_definitions(kys_ui PUBLIC ASIO_DISABLE_THREADS)
    endif()
    add_library(kys_gui STATIC
        kys_frontend.cpp kys_gui_context.cpp kys_gui_resources.cpp kys_gui_renderer.cpp
        kys_gui_input.cpp kys_touch.cpp kys_gui_menus.cpp kys_gui_settings.cpp kys_gui_exploration.cpp kys_gui_travel.cpp
        kys_draw.cpp kys_main.cpp kys_presenter.cpp kys_floor_cursor.cpp kys_title_dragon.cpp kys_acrylic.cpp
        kys_palette.cpp kys_sprite.cpp kys_effect_layers.cpp kys_sprite_batch.cpp
        kys_audio.cpp kys_assets.cpp kys_gui_utils.cpp mods/dragon_fighters.cpp mods/dragon_portraits.cpp
        mods/dragon_guide.cpp kys_gui_guide.cpp)
    # The offline combat atlas reads the same zero-based points as the renderer.
    dragon_table(kys_gui dragon_pivots)
    dragon_table(kys_gui dragon_speakers)
    target_link_libraries(kys_gui PUBLIC kys_backend kys_ui kys::map_effects SDL3::SDL3 SDL3_image::SDL3_image SDL3_ttf::SDL3_ttf SDL3_mixer::SDL3_mixer)
    target_link_libraries(kys_gui PRIVATE glaze::glaze)
    if(ANDROID)
        add_library(kys SHARED main.cpp)
        set_target_properties(kys PROPERTIES OUTPUT_NAME main)
    else()
        add_executable(kys main.cpp)
        set_target_properties(kys PROPERTIES OUTPUT_NAME kys-dragon)
    endif()
    target_link_libraries(kys PRIVATE kys_gui)
    if(KYS_BUILD_UI_DEMO AND NOT EMSCRIPTEN)
        add_executable(kys_ui_demo examples/ui_flow.cpp)
        target_link_libraries(kys_ui_demo PRIVATE kys_gui)
    endif()
    if(EMSCRIPTEN)
        target_sources(kys PRIVATE kys_web.cpp)
        set(web_name kys-dragon)
        if(KYS_WEB_THREADS)
            set(web_name kys-dragon-mt)
            target_link_options(kys PRIVATE -pthread "-sPTHREAD_POOL_SIZE=Math.min(navigator.hardwareConcurrency||2,4)")
        endif()
        target_link_libraries(kys_gui PUBLIC bz2 brotlidec brotlicommon)
        target_link_directories(kys PRIVATE "${WASM_DEPS_DIR}/lib")
        if(KYS_WEB_DEVELOPMENT)
            set(web_compile -Os)
            set(web_link -O1)
        else()
            set(web_compile -O3)
            set(web_link -O3)
        endif()
        foreach(target IN ITEMS kys_backend kys_gui kys_ui kys_map_effects kys)
            target_compile_options(${target} PRIVATE ${web_compile} -fexceptions)
        endforeach()
        target_link_options(kys PRIVATE
            ${web_link} -sASYNCIFY -sASYNCIFY_STACK_SIZE=262144 -sSTACK_SIZE=1048576
            -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=134217728
            -sFORCE_FILESYSTEM=1 -lidbfs.js -sASYNCIFY_IMPORTS=__syscall_openat
            -sNO_DISABLE_EXCEPTION_CATCHING -sASSERTIONS=1
            "-sEXPORTED_RUNTIME_METHODS=['FS','IDBFS','ccall','UTF8ToString','stringToUTF8']"
            --pre-js "${CMAKE_CURRENT_SOURCE_DIR}/../web/runtime.js")
        set_target_properties(kys PROPERTIES OUTPUT_NAME ${web_name} SUFFIX .js
            RUNTIME_OUTPUT_DIRECTORY "${KYS_WEB_OUTPUT}"
            LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../web/runtime.js")
    endif()
endif()
if(KYS_BUILD_MCP)
    add_library(kys_commands STATIC kys_commands.cpp kys_replay.cpp)
    target_link_libraries(kys_commands PUBLIC kys_backend PRIVATE glaze::glaze)
    foreach(target IN ITEMS kys_mcp kys_cli)
        add_executable(${target} ${target}.cpp)
        target_link_libraries(${target} PRIVATE kys_commands)
    endforeach()
    if(KYS_BUILD_GUI AND NOT EMSCRIPTEN)
        target_sources(kys_cli PRIVATE kys_capture.cpp)
        target_link_libraries(kys_cli PRIVATE kys_gui)
        target_compile_definitions(kys_cli PRIVATE KYS_ENABLE_CAPTURE)
        add_executable(kys_effect_baker ../tools/hd/eft_baker.cpp)
        target_link_libraries(kys_effect_baker PRIVATE kys_gui)
        add_executable(kys_fighter_baker ../tools/hd/fighter_baker.cpp)
        target_link_libraries(kys_fighter_baker PRIVATE kys_gui)
        add_executable(kys_tile_baker ../tools/hd/tile_baker.cpp)
        target_link_libraries(kys_tile_baker PRIVATE kys_gui glaze::glaze)
    endif()
endif()

include(CTest)
if(BUILD_TESTING AND NOT EMSCRIPTEN AND NOT ANDROID)
    find_package(Catch2 3 CONFIG REQUIRED)
    include(Catch)
    set(KYS_GAME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../game-data" CACHE PATH "Dragon data for integration tests")
    function(kys_test_suite suite library prefix coverage)
        if(coverage STREQUAL "INTEGRATION" AND NOT KYS_INTEGRATION_TESTS)
            return()
        endif()

        set(target kys_${suite}_tests)
        add_executable(${target} tests/${suite}_tests.cpp)
        if("CUSTOM_MAIN" IN_LIST ARGN)
            target_link_libraries(${target} PRIVATE ${library} Catch2::Catch2)
        else()
            target_link_libraries(${target} PRIVATE ${library} Catch2::Catch2WithMain)
        endif()

        if(NOT coverage STREQUAL "INTEGRATION")
            catch_discover_tests(${target} TEST_PREFIX "${prefix}." TEST_SPEC "~[.]~[integration]"
                PROPERTIES LABELS unit TIMEOUT 45)
        endif()
        if(KYS_INTEGRATION_TESTS AND NOT coverage STREQUAL "UNIT")
            catch_discover_tests(${target} TEST_PREFIX "${prefix}." TEST_SPEC "[integration]"
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
                PROPERTIES LABELS integration TIMEOUT 90 SKIP_RETURN_CODE 4
                    ENVIRONMENT "KYS_TEST_GAME_DIR=${KYS_GAME_DIR}")
        endif()
    endfunction()

    kys_test_suite(gameplay kys_backend gameplay_regressions UNIT)
    target_sources(kys_gameplay_tests PRIVATE tests/packed_tests.cpp)
    kys_test_suite(travel kys_backend dragon_travel INTEGRATION)
    kys_test_suite(event kys_backend dragon_events INTEGRATION)
    if(KYS_BUILD_GUI)
        kys_test_suite(ui kys_gui ui_coroutines MIXED CUSTOM_MAIN)
        kys_test_suite(rendering kys_gui rendering_regressions MIXED)
        kys_test_suite(portrait kys_gui portrait_regressions MIXED)
        kys_test_suite(environment kys_gui environment_regressions UNIT)
        kys_test_suite(guide_rules kys_gui guide_rules UNIT)
        kys_test_suite(guide kys_gui dragon_guide INTEGRATION CUSTOM_MAIN)
    endif()
endif()
