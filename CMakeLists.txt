cmake_minimum_required(VERSION 3.21)
project(RenderLoom VERSION 0.1.0 LANGUAGES C CXX)

option(RENDERLOOM_BUILD_TESTS "Build the test suite" ON)
option(RENDERLOOM_BUILD_CLI "Build the renderloom command line tool" ON)
option(RENDERLOOM_ENABLE_THREAD_RUNTIME "Embed QuickJS-ng and enable the thread runtime" ON)
option(RENDERLOOM_RASTER_LUNASVG "Build the LunaSVG raster adapter" ON)
option(RENDERLOOM_RASTER_QT "Build the QtSvg raster adapter" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

find_package(Threads REQUIRED)

add_library(renderloom_warnings INTERFACE)
if(MSVC)
    target_compile_options(renderloom_warnings INTERFACE /W4)
else()
    target_compile_options(renderloom_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow)
endif()

# ---------------------------------------------------------------------------
# Embedded JavaScript runtime (QuickJS-ng)
# ---------------------------------------------------------------------------
set(RENDERLOOM_HAS_QUICKJS OFF)
set(RENDERLOOM_QUICKJS_EXE_TARGET "")

if(RENDERLOOM_ENABLE_THREAD_RUNTIME)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/quickjs-ng/CMakeLists.txt")
        set(QJS_BUILD_LIBC OFF CACHE BOOL "" FORCE)
        set(QJS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(QJS_BUILD_CLI_STATIC OFF CACHE BOOL "" FORCE)
        set(QJS_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
        add_subdirectory(third_party/quickjs-ng EXCLUDE_FROM_ALL)
        set(RENDERLOOM_HAS_QUICKJS ON)
        set(RENDERLOOM_QUICKJS_EXE_TARGET qjs_exe)
        message(STATUS "RenderLoom: embedding QuickJS-ng from third_party/quickjs-ng")
    else()
        message(WARNING
            "RenderLoom: third_party/quickjs-ng is missing; the thread runtime will be disabled.\n"
            "Run tools/fetch-deps.sh to fetch the pinned revision.")
    endif()
endif()

# ---------------------------------------------------------------------------
# Core library: no Qt, no raster dependency
# ---------------------------------------------------------------------------
add_library(renderloom STATIC
    src/types.cpp
    src/protocol.cpp
    src/svg/svg_document.cpp
    src/runtime/lane_pool.cpp
    src/runtime/process/process_engine.cpp
    src/runtime/thread/thread_engine.cpp
    src/raster/registry.cpp
    src/renderer.cpp)
add_library(renderloom::renderloom ALIAS renderloom)

target_include_directories(renderloom
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_link_libraries(renderloom PUBLIC Threads::Threads)
target_link_libraries(renderloom PRIVATE renderloom_warnings)

if(RENDERLOOM_HAS_QUICKJS)
    target_link_libraries(renderloom PRIVATE qjs)
    target_compile_definitions(renderloom PRIVATE RENDERLOOM_HAS_QUICKJS)
endif()

# ---------------------------------------------------------------------------
# Optional raster adapters
# ---------------------------------------------------------------------------
set(RENDERLOOM_LUNASVG_TARGET "")
if(RENDERLOOM_RASTER_LUNASVG)
    find_package(lunasvg CONFIG QUIET)
    if(lunasvg_FOUND)
        add_library(renderloom_raster_lunasvg STATIC src/raster/lunasvg_rasterizer.cpp)
        add_library(renderloom::raster_lunasvg ALIAS renderloom_raster_lunasvg)
        target_link_libraries(renderloom_raster_lunasvg PUBLIC renderloom PRIVATE lunasvg::lunasvg)
        set(RENDERLOOM_LUNASVG_TARGET renderloom_raster_lunasvg)
        message(STATUS "RenderLoom: LunaSVG raster adapter enabled")
    else()
        message(STATUS "RenderLoom: LunaSVG not found; raster adapter skipped")
    endif()
endif()

set(RENDERLOOM_QT_TARGET "")
if(RENDERLOOM_RASTER_QT)
    find_package(Qt6 COMPONENTS Gui Svg QUIET)
    if(Qt6_FOUND)
        add_library(renderloom_raster_qt STATIC src/raster/qt_rasterizer.cpp)
        add_library(renderloom::raster_qt ALIAS renderloom_raster_qt)
        target_link_libraries(renderloom_raster_qt PUBLIC renderloom PRIVATE Qt6::Gui Qt6::Svg)
        set(RENDERLOOM_QT_TARGET renderloom_raster_qt)
        message(STATUS "RenderLoom: QtSvg raster adapter enabled (Qt ${Qt6_VERSION})")
    else()
        message(STATUS "RenderLoom: Qt6 Svg not found; QtSvg raster adapter skipped")
    endif()
endif()

# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------
if(RENDERLOOM_BUILD_CLI)
    add_executable(renderloom_cli tools/renderloom_cli.cpp)
    set_target_properties(renderloom_cli PROPERTIES OUTPUT_NAME renderloom)
    target_include_directories(renderloom_cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
    target_link_libraries(renderloom_cli PRIVATE renderloom)
    target_link_libraries(renderloom_cli PRIVATE renderloom_warnings)

    if(RENDERLOOM_LUNASVG_TARGET)
        target_link_libraries(renderloom_cli PRIVATE ${RENDERLOOM_LUNASVG_TARGET})
        target_compile_definitions(renderloom_cli PRIVATE RENDERLOOM_CLI_HAS_LUNASVG)
    endif()
    if(RENDERLOOM_QT_TARGET)
        target_link_libraries(renderloom_cli PRIVATE ${RENDERLOOM_QT_TARGET} Qt6::Gui Qt6::Svg)
        target_compile_definitions(renderloom_cli PRIVATE RENDERLOOM_CLI_HAS_QT)
    endif()

    if(RENDERLOOM_QUICKJS_EXE_TARGET)
        add_dependencies(renderloom_cli qjs_exe)
    endif()
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(RENDERLOOM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
