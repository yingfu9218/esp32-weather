cmake_minimum_required(VERSION 3.20)
project(weather_sim C)
set(CMAKE_C_STANDARD 11)

include(FetchContent)
# LVGL is vendored locally under third_party/lvgl (extracted from the release/v9.3
# tarball) to avoid git clone failures on flaky networks. tools/fetch_lvgl.sh
# (re)populates it. Falls back to a git clone if the vendored copy is absent.
if(EXISTS ${CMAKE_SOURCE_DIR}/third_party/lvgl/lvgl.h)
  FetchContent_Declare(lvgl SOURCE_DIR ${CMAKE_SOURCE_DIR}/third_party/lvgl)
else()
  FetchContent_Declare(lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG release/v9.3
    GIT_SHALLOW TRUE)
endif()
FetchContent_MakeAvailable(lvgl)

target_include_directories(lvgl PUBLIC ${CMAKE_SOURCE_DIR})
target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)

# LVGL itself compiles the SDL driver (LV_USE_SDL=1), so it needs the SDL2 headers.
target_include_directories(lvgl PUBLIC ${SDL2_INCLUDE_DIRS})

file(GLOB UI_SRC
  ${CMAKE_SOURCE_DIR}/ui/*.c
  ${CMAKE_SOURCE_DIR}/ui/pages/*.c
  ${CMAKE_SOURCE_DIR}/ui/assets/*.c)

add_executable(weather_sim sim/main.c ${UI_SRC})
target_include_directories(weather_sim PRIVATE
  ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/ui ${SDL2_INCLUDE_DIRS})
target_link_directories(weather_sim PRIVATE ${SDL2_LIBRARY_DIRS})
target_link_libraries(weather_sim PRIVATE lvgl ${SDL2_LIBRARIES})
