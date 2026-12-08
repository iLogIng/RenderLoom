function(renderloom_add_test name)
    cmake_parse_arguments(T "" "" "SOURCES;LIBS;DEFS" ${ARGN})
    add_executable(${name} ${T_SOURCES})
    target_link_libraries(${name} PRIVATE renderloom ${T_LIBS} renderloom_warnings)
    target_include_directories(${name} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/third_party)
    target_compile_definitions(${name} PRIVATE
        RENDERLOOM_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures"
        RENDERLOOM_TEST_DIST="${CMAKE_SOURCE_DIR}/resource/renderer/dist"
        ${T_DEFS})
    if(TARGET qjs_exe)
        target_compile_definitions(${name} PRIVATE
            RENDERLOOM_TEST_QJS="$<TARGET_FILE:qjs_exe>")
        add_dependencies(${name} qjs_exe)
    endif()
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 600
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endfunction()

renderloom_add_test(test_core SOURCES test_core.cpp)
renderloom_add_test(test_process_runtime SOURCES test_process_runtime.cpp)
renderloom_add_test(test_thread_runtime SOURCES test_thread_runtime.cpp)
renderloom_add_test(test_parity SOURCES test_parity.cpp)
renderloom_add_test(test_concurrency SOURCES test_concurrency.cpp)

if(RENDERLOOM_LUNASVG_TARGET OR RENDERLOOM_QT_TARGET)
    set(RASTER_LIBS "")
    set(RASTER_DEFS "")
    if(RENDERLOOM_LUNASVG_TARGET)
        list(APPEND RASTER_LIBS ${RENDERLOOM_LUNASVG_TARGET})
    endif()
    if(RENDERLOOM_QT_TARGET)
        list(APPEND RASTER_LIBS ${RENDERLOOM_QT_TARGET} Qt6::Gui Qt6::Svg)
        list(APPEND RASTER_DEFS RENDERLOOM_TEST_HAS_QT)
    endif()
    renderloom_add_test(test_raster
        SOURCES test_raster.cpp
        LIBS ${RASTER_LIBS}
        DEFS ${RASTER_DEFS})
endif()

# Regression guard: the CLI must stay headless and must not need a writable
# user config root (the sandboxed KDE theme path used to raise a modal dialog).
if(RENDERLOOM_QT_TARGET AND RENDERLOOM_BUILD_CLI)
    add_test(NAME test_cli_headless_qt
        COMMAND ${CMAKE_BINARY_DIR}/renderloom render
            --kind mermaid
            --file ${CMAKE_SOURCE_DIR}/tests/fixtures/mermaid/flowchart.mmd
            --raster qtsvg
            --scale 2
            --png ${CMAKE_CURRENT_BINARY_DIR}/cli-headless.png
            --json)
    set_tests_properties(test_cli_headless_qt PROPERTIES
        ENVIRONMENT "HOME=/nonexistent;XDG_CONFIG_HOME=;XDG_CACHE_HOME=;QT_QPA_PLATFORM="
        TIMEOUT 60)
endif()
