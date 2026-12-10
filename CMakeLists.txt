cmake_minimum_required(VERSION 3.21)
project(RenderLoom VERSION 0.1.0 LANGUAGES C CXX)

option(RENDERLOOM_BUILD_TESTS "Build the test suite" ON)
option(RENDERLOOM_BUILD_CLI "Build the renderloom command line tool" ON)
option(RENDERLOOM_ENABLE_THREAD_RUNTIME "Build the embedded QuickJS-ng runtime component" ON)
option(RENDERLOOM_ENABLE_PROCESS_RUNTIME "Build the POSIX qjs subprocess runtime" ON)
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
set(RENDERLOOM_HAS_THREAD_RUNTIME OFF)
set(RENDERLOOM_QJS_EXE_TARGET "")

if(RENDERLOOM_ENABLE_THREAD_RUNTIME)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/quickjs-ng/CMakeLists.txt")
        set(QJS_BUILD_LIBC OFF CACHE BOOL "" FORCE)
        set(QJS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(QJS_BUILD_CLI_STATIC OFF CACHE BOOL "" FORCE)
        set(QJS_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
        add_subdirectory(third_party/quickjs-ng EXCLUDE_FROM_ALL)
        set(RENDERLOOM_HAS_THREAD_RUNTIME ON)
        set(RENDERLOOM_QJS_EXE_TARGET qjs_exe)
        message(STATUS "RenderLoom: embedding QuickJS-ng from third_party/quickjs-ng")
    else()
        message(WARNING
            "RenderLoom: third_party/quickjs-ng is missing; renderloom::runtime-thread "
            "will not be built. Run tools/fetch-deps.sh to fetch the pinned revision.")
    endif()
endif()

# ---------------------------------------------------------------------------
# Core: types, errors, job table, SVG normalization, post-processing and the
# renderer facade. No JavaScript engine, no Qt, no raster dependency.
# ---------------------------------------------------------------------------
add_library(renderloom_core STATIC
    src/core/Errors.cpp
    src/core/JobTable.cpp
    src/core/PostPipeline.cpp
    src/core/Renderer.cpp
    src/core/SvgDocument.cpp
    src/core/Types.cpp
    src/core/WorkerProtocol.cpp)
add_library(renderloom::core ALIAS renderloom_core)
add_library(renderloom::renderer ALIAS renderloom_core)

target_include_directories(renderloom_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_link_libraries(renderloom_core PUBLIC Threads::Threads)
target_link_libraries(renderloom_core PRIVATE renderloom_warnings)

# Shared lane scheduling used by both runtime components. Kept in its own
# object library so linking both runtimes does not duplicate the symbols.
add_library(renderloom_lane_pool STATIC src/runtime/LanePool.cpp)
target_include_directories(renderloom_lane_pool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(renderloom_lane_pool PUBLIC renderloom_core)
target_link_libraries(renderloom_lane_pool PRIVATE renderloom_warnings)

# ---------------------------------------------------------------------------
# Runtime components
# ---------------------------------------------------------------------------
if(RENDERLOOM_HAS_THREAD_RUNTIME)
    add_library(renderloom_runtime_thread STATIC
        src/runtime/thread/QuickJsEngine.cpp
        src/runtime/thread/ThreadRuntime.cpp)
    add_library(renderloom::runtime-thread ALIAS renderloom_runtime_thread)

    target_include_directories(renderloom_runtime_thread
        PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(renderloom_runtime_thread
        PUBLIC renderloom_core
        PRIVATE renderloom_lane_pool qjs renderloom_warnings)
    target_compile_definitions(renderloom_runtime_thread PRIVATE RENDERLOOM_HAS_QUICKJS)
    message(STATUS "RenderLoom: renderloom::runtime-thread enabled")
endif()

if(UNIX AND RENDERLOOM_ENABLE_PROCESS_RUNTIME)
    add_library(renderloom_runtime_process STATIC
        src/runtime/process/ProcessEngine.cpp
        src/runtime/process/ProcessRuntime.cpp)
    add_library(renderloom::runtime-process ALIAS renderloom_runtime_process)

    target_include_directories(renderloom_runtime_process
        PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(renderloom_runtime_process
        PUBLIC renderloom_core
        PRIVATE renderloom_lane_pool renderloom_warnings)
    message(STATUS "RenderLoom: renderloom::runtime-process enabled")
elseif(NOT UNIX)
    message(STATUS "RenderLoom: renderloom::runtime-process is POSIX-only and will not be built")
else()
    message(STATUS "RenderLoom: renderloom::runtime-process disabled by "
                   "RENDERLOOM_ENABLE_PROCESS_RUNTIME")
endif()

# ---------------------------------------------------------------------------
# Optional raster adapters
# ---------------------------------------------------------------------------
set(RENDERLOOM_LUNASVG_TARGET "")
if(RENDERLOOM_RASTER_LUNASVG)
    find_package(lunasvg CONFIG QUIET)
    if(lunasvg_FOUND)
        add_library(renderloom_raster_lunasvg STATIC src/raster/LunaSvgRasterizer.cpp)
        add_library(renderloom::raster-lunasvg ALIAS renderloom_raster_lunasvg)
        target_include_directories(renderloom_raster_lunasvg
            PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
        target_link_libraries(renderloom_raster_lunasvg
            PUBLIC renderloom_core
            PRIVATE lunasvg::lunasvg renderloom_warnings)
        set(RENDERLOOM_LUNASVG_TARGET renderloom_raster_lunasvg)
        message(STATUS "RenderLoom: renderloom::raster-lunasvg enabled")
    else()
        message(STATUS "RenderLoom: LunaSVG not found; raster-lunasvg skipped")
    endif()
endif()

set(RENDERLOOM_QT_TARGET "")
if(RENDERLOOM_RASTER_QT)
    find_package(Qt6 COMPONENTS Gui Svg QUIET)
    if(Qt6_FOUND)
        add_library(renderloom_raster_qtsvg STATIC src/raster/QtSvgRasterizer.cpp)
        add_library(renderloom::raster-qtsvg ALIAS renderloom_raster_qtsvg)
        target_include_directories(renderloom_raster_qtsvg
            PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
        target_link_libraries(renderloom_raster_qtsvg
            PUBLIC renderloom_core
            PRIVATE Qt6::Gui Qt6::Svg renderloom_warnings)
        set(RENDERLOOM_QT_TARGET renderloom_raster_qtsvg)
        message(STATUS "RenderLoom: renderloom::raster-qtsvg enabled (Qt ${Qt6_VERSION})")
    else()
        message(STATUS "RenderLoom: Qt6 Svg not found; raster-qtsvg skipped")
    endif()
endif()

# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------
if(RENDERLOOM_BUILD_CLI)
    add_executable(renderloom_cli tools/renderloom_cli.cpp)
    set_target_properties(renderloom_cli PROPERTIES OUTPUT_NAME renderloom)
    target_include_directories(renderloom_cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
    target_link_libraries(renderloom_cli PRIVATE renderloom_core renderloom_warnings)

    if(RENDERLOOM_HAS_THREAD_RUNTIME)
        target_link_libraries(renderloom_cli PRIVATE renderloom_runtime_thread)
        target_compile_definitions(renderloom_cli PRIVATE RENDERLOOM_CLI_HAS_THREAD_RUNTIME)
        add_dependencies(renderloom_cli qjs_exe)
    endif()
    if(UNIX AND RENDERLOOM_ENABLE_PROCESS_RUNTIME)
        target_link_libraries(renderloom_cli PRIVATE renderloom_runtime_process)
        target_compile_definitions(renderloom_cli PRIVATE RENDERLOOM_CLI_HAS_PROCESS_RUNTIME)
    endif()
    if(RENDERLOOM_LUNASVG_TARGET)
        target_link_libraries(renderloom_cli PRIVATE ${RENDERLOOM_LUNASVG_TARGET})
        target_compile_definitions(renderloom_cli PRIVATE RENDERLOOM_CLI_HAS_LUNASVG)
    endif()
    if(RENDERLOOM_QT_TARGET)
        target_link_libraries(renderloom_cli PRIVATE ${RENDERLOOM_QT_TARGET} Qt6::Gui Qt6::Svg)
        target_compile_definitions(renderloom_cli PRIVATE RENDERLOOM_CLI_HAS_QT)
    endif()
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(RENDERLOOM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
