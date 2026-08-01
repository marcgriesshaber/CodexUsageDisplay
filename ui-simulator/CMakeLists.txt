cmake_minimum_required(VERSION 3.20)
project(codex_meter_ui_simulator LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(LVGL_LOCAL_DIR
    "${CMAKE_CURRENT_LIST_DIR}/../firmware/managed_components/lvgl__lvgl")
set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_LIST_DIR}/lv_conf.h" CACHE PATH "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)

if(EXISTS "${LVGL_LOCAL_DIR}/CMakeLists.txt")
    set(LVGL_SOURCE_DIR "${LVGL_LOCAL_DIR}")
else()
    include(FetchContent)
    FetchContent_Declare(
        lvgl_source
        GIT_REPOSITORY https://github.com/lvgl/lvgl.git
        GIT_TAG v9.5.0
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(lvgl_source)
    set(LVGL_SOURCE_DIR "${lvgl_source_SOURCE_DIR}")
endif()

if(NOT TARGET lvgl)
    add_subdirectory("${LVGL_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/lvgl")
endif()
target_link_libraries(lvgl PUBLIC PkgConfig::SDL2)

add_executable(
    codex_meter_ui_simulator
    main.c
    ../firmware/main/meter_ui.c
    ../firmware/main/meter_activity_policy.c
    ../firmware/main/meter_battery_policy.c
)
target_include_directories(
    codex_meter_ui_simulator
    PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/compat"
        "${CMAKE_CURRENT_LIST_DIR}/../firmware/main"
)
target_compile_definitions(codex_meter_ui_simulator PRIVATE METER_UI_SIMULATOR=1)
if(MSVC)
    target_compile_options(
        codex_meter_ui_simulator
        PRIVATE "/FI${CMAKE_CURRENT_LIST_DIR}/compat/sdkconfig.h"
    )
else()
    target_compile_options(
        codex_meter_ui_simulator
        PRIVATE "-include${CMAKE_CURRENT_LIST_DIR}/compat/sdkconfig.h"
    )
endif()
target_link_libraries(
    codex_meter_ui_simulator
    PRIVATE
        lvgl
        PkgConfig::SDL2
)

if(MSVC)
    target_compile_options(codex_meter_ui_simulator PRIVATE /W4)
else()
    target_compile_options(
        codex_meter_ui_simulator
        PRIVATE -Wall -Wextra -Wpedantic
    )
endif()
