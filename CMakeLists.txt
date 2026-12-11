cmake_minimum_required(VERSION 3.21)
project(RenderLoom VERSION 0.1.0 LANGUAGES C CXX)

include(GNUInstallDirs)

option(RENDERLOOM_BUILD_TESTS "Build the test suite" ON)
option(RENDERLOOM_BUILD_CLI "Build the renderloom command line tool" ON)
option(RENDERLOOM_ENABLE_THREAD_RUNTIME "Build the embedded QuickJS-ng runtime component" ON)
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

set(RENDERLOOM_HAS_THREAD_RUNTIME OFF)
if(RENDERLOOM_ENABLE_THREAD_RUNTIME)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/quickjs-ng/quickjs.c")
        # Compile QuickJS into the runtime component instead of exposing a
        # separate qjs target. The runtime static library is then self-contained
        # for external consumers; QuickJS headers remain private.
        add_library(renderloom_quickjs OBJECT
            third_party/quickjs-ng/dtoa.c
            third_party/quickjs-ng/libregexp.c
            third_party/quickjs-ng/libunicode.c
            third_party/quickjs-ng/quickjs.c)
        set_target_properties(renderloom_quickjs PROPERTIES
            C_STANDARD 11
            C_STANDARD_REQUIRED ON
            POSITION_INDEPENDENT_CODE ON)
        target_include_directories(renderloom_quickjs PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/quickjs-ng)
        if(WIN32)
            target_compile_definitions(renderloom_quickjs PRIVATE
                WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
        else()
            target_compile_definitions(renderloom_quickjs PRIVATE _GNU_SOURCE)
        endif()
        set(RENDERLOOM_HAS_THREAD_RUNTIME ON)
        message(STATUS "RenderLoom: embedding QuickJS-ng from third_party/quickjs-ng")
    else()
        message(WARNING
            "RenderLoom: third_party/quickjs-ng is missing; renderloom::runtime-thread "
            "will not be built. Run tools/fetch-deps.sh to fetch the pinned revision.")
    endif()
endif()

# ---------------------------------------------------------------------------
# Core: types, errors, job table, SVG parsing/policy/normalization, post-processing and the
# renderer facade. No JavaScript engine, no Qt, no raster dependency.
# ---------------------------------------------------------------------------
add_library(renderloom_core STATIC
    src/core/Errors.cpp
    src/core/JobTable.cpp
    src/core/PostPipeline.cpp
    src/core/Renderer.cpp
    src/core/SvgDocument.cpp
    src/core/Types.cpp
    src/core/JsBridge.cpp)
add_library(renderloom::core ALIAS renderloom_core)
add_library(renderloom_renderer INTERFACE)
target_link_libraries(renderloom_renderer INTERFACE renderloom_core)
add_library(renderloom::renderer ALIAS renderloom_renderer)
set_target_properties(renderloom_core PROPERTIES EXPORT_NAME core)
set_target_properties(renderloom_renderer PROPERTIES EXPORT_NAME renderer)

target_include_directories(renderloom_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/pugixml)
# Vendored XML implementation is compiled as an object library so its warnings
# and include paths never leak into the public core target.
add_library(renderloom_pugixml OBJECT third_party/pugixml/pugixml.cpp)
target_include_directories(renderloom_pugixml PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_compile_definitions(renderloom_pugixml PRIVATE PUGIXML_NO_EXCEPTIONS)
target_sources(renderloom_core PRIVATE $<TARGET_OBJECTS:renderloom_pugixml>)

target_compile_definitions(renderloom_core PRIVATE PUGIXML_NO_EXCEPTIONS)
target_link_libraries(renderloom_core PUBLIC Threads::Threads)
target_link_libraries(renderloom_core PRIVATE $<BUILD_INTERFACE:renderloom_warnings>)

# ---------------------------------------------------------------------------
# Runtime components
# ---------------------------------------------------------------------------
if(RENDERLOOM_HAS_THREAD_RUNTIME)
    add_library(renderloom_runtime_thread STATIC
        src/runtime/LanePool.cpp
        src/runtime/thread/QuickJsEngine.cpp
        src/runtime/thread/ThreadRuntime.cpp)
    add_library(renderloom::runtime-thread ALIAS renderloom_runtime_thread)
    set_target_properties(renderloom_runtime_thread PROPERTIES EXPORT_NAME runtime-thread)

    target_sources(renderloom_runtime_thread PRIVATE
        $<TARGET_OBJECTS:renderloom_quickjs>)
    target_include_directories(renderloom_runtime_thread
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/quickjs-ng)
    target_link_libraries(renderloom_runtime_thread
        PUBLIC renderloom_core
        PRIVATE $<BUILD_INTERFACE:renderloom_warnings>)
    if(NOT WIN32)
        target_link_libraries(renderloom_runtime_thread PRIVATE m ${CMAKE_DL_LIBS})
    endif()
    target_compile_definitions(renderloom_runtime_thread PRIVATE RENDERLOOM_HAS_QUICKJS)
    message(STATUS "RenderLoom: renderloom::runtime-thread enabled")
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
        set_target_properties(renderloom_raster_lunasvg PROPERTIES EXPORT_NAME raster-lunasvg)
        target_include_directories(renderloom_raster_lunasvg
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(renderloom_raster_lunasvg
            PUBLIC renderloom_core
            PRIVATE lunasvg::lunasvg $<BUILD_INTERFACE:renderloom_warnings>)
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
        set_target_properties(renderloom_raster_qtsvg PROPERTIES EXPORT_NAME raster-qtsvg)
        target_include_directories(renderloom_raster_qtsvg
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(renderloom_raster_qtsvg
            PUBLIC renderloom_core
            PRIVATE Qt6::Gui Qt6::Svg $<BUILD_INTERFACE:renderloom_warnings>)
        set(RENDERLOOM_QT_TARGET renderloom_raster_qtsvg)
        message(STATUS "RenderLoom: renderloom::raster-qtsvg enabled (Qt ${Qt6_VERSION})")
    else()
        message(STATUS "RenderLoom: Qt6 Svg not found; raster-qtsvg skipped")
    endif()
endif()

set(RENDERLOOM_HAS_LUNASVG OFF)
if(RENDERLOOM_LUNASVG_TARGET)
    set(RENDERLOOM_HAS_LUNASVG ON)
endif()
set(RENDERLOOM_HAS_QT OFF)
if(RENDERLOOM_QT_TARGET)
    set(RENDERLOOM_HAS_QT ON)
endif()

# ---------------------------------------------------------------------------
# Install / CMake package
# ---------------------------------------------------------------------------
include(CMakePackageConfigHelpers)

set(RENDERLOOM_INSTALL_CMAKEDIR
    "${CMAKE_INSTALL_LIBDIR}/cmake/RenderLoom" CACHE STRING
    "Install directory for the RenderLoom CMake package")

install(TARGETS renderloom_core renderloom_renderer
    EXPORT RenderLoomTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

if(TARGET renderloom_runtime_thread)
    install(TARGETS renderloom_runtime_thread
        EXPORT RenderLoomTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
endif()
if(TARGET renderloom_raster_lunasvg)
    install(TARGETS renderloom_raster_lunasvg
        EXPORT RenderLoomTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
endif()
if(TARGET renderloom_raster_qtsvg)
    install(TARGETS renderloom_raster_qtsvg
        EXPORT RenderLoomTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
endif()

install(DIRECTORY include/renderloom
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT RenderLoomTargets
    FILE RenderLoomTargets.cmake
    NAMESPACE renderloom::
    DESTINATION ${RENDERLOOM_INSTALL_CMAKEDIR})

configure_package_config_file(
    cmake/RenderLoomConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/RenderLoomConfig.cmake"
    INSTALL_DESTINATION ${RENDERLOOM_INSTALL_CMAKEDIR})
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/RenderLoomConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/RenderLoomConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/RenderLoomConfigVersion.cmake"
    DESTINATION ${RENDERLOOM_INSTALL_CMAKEDIR})

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/js/dist/manifest.json")
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/js/dist/"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/renderloom/bundles)
endif()
install(FILES LICENSE THIRD_PARTY.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR})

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

if(TARGET renderloom_cli)
    install(TARGETS renderloom_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(RENDERLOOM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
