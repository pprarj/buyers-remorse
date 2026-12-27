cmake_minimum_required(VERSION 3.21)

# ---------------------------------------------------------------------------
# Buyer's Remorse - SKSE plugin.
# ---------------------------------------------------------------------------

project(
    BuyersRemorse
    VERSION 1.0.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/Version.h"
    @ONLY
)

# CommonLibSSE-NG comes from the git submodule at extern/commonlibsse-ng
# (alandtse/CommonLibVR, branch ng), pinned to v6.7.1 = 70c1acd.
# SE and AE in one DLL; no VR build.
set(BUILD_TESTS OFF CACHE BOOL "Disable CommonLibSSE-NG tests in consumer" FORCE)
set(ENABLE_SKYRIM_SE ON CACHE BOOL "SE/AE build" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "SE/AE build" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "The SE/AE DLL does not target VR" FORCE)
add_subdirectory(extern/commonlibsse-ng EXCLUDE_FROM_ALL)

include(extern/commonlibsse-ng/cmake/CommonLibSSE.cmake)

add_commonlibsse_plugin(
    ${PROJECT_NAME}
    AUTHOR "Awrawra"
    SOURCES
        src/plugin.cpp
        src/PluginDeclaration.cpp
        src/Engine.cpp
        src/Settings.cpp
        src/Page.cpp
        src/BarHint.cpp
        src/core/Core.cpp
)

# Drop the generated SKSE declaration: it cannot express the Address Library
# format 5 bit that runtime 1.7.x requires; src/PluginDeclaration.cpp replaces
# it. Leaving both would fail to link on SKSEPlugin_Version.
get_target_property(br_sources ${PROJECT_NAME} SOURCES)
list(REMOVE_ITEM br_sources "${CMAKE_CURRENT_BINARY_DIR}/__${PROJECT_NAME}Plugin.cpp")
set_target_properties(${PROJECT_NAME} PROPERTIES SOURCES "${br_sources}")

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)

target_compile_options(${PROJECT_NAME} PRIVATE "/utf-8")
# windows.h would otherwise turn std::min/std::max into macros.
target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX)

target_include_directories(${PROJECT_NAME} PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)

target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)

# Reproducible build: without /Brepro the linker stamps the wall clock into the
# PE header and two builds of one source differ.
if(MSVC)
    target_link_options(${PROJECT_NAME} PRIVATE "/Brepro")
endif()

# Host test of the pure layer: no engine, no SKSE, runs without the game.
add_executable(br_core_tests EXCLUDE_FROM_ALL tests/core_tests.cpp src/core/Core.cpp)
target_compile_features(br_core_tests PRIVATE cxx_std_23)
target_compile_options(br_core_tests PRIVATE "/utf-8" "/W4")
target_compile_definitions(br_core_tests PRIVATE NOMINMAX)
target_include_directories(br_core_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

# ---------------------------------------------------------------------------
# Optional deploy: with -DBR_OUTPUT_FOLDER=... (or the environment variable of
# the same name) the DLL is copied there after each build. Empty by default,
# so a build writes nothing outside the build folder.
# ---------------------------------------------------------------------------
if(NOT DEFINED BR_OUTPUT_FOLDER AND DEFINED ENV{BR_OUTPUT_FOLDER})
    set(BR_OUTPUT_FOLDER "$ENV{BR_OUTPUT_FOLDER}")
endif()

if(BR_OUTPUT_FOLDER)
    message(STATUS "DLL deploy folder: ${BR_OUTPUT_FOLDER}")
    add_custom_command(
        TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${BR_OUTPUT_FOLDER}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:${PROJECT_NAME}>" "${BR_OUTPUT_FOLDER}"
        VERBATIM
    )
endif()
