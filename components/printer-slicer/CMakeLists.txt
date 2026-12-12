cmake_minimum_required(VERSION 3.20)
project(XosPrinterSlicer LANGUAGES CXX)

option(PRINTER_SLICER_ENABLE_PHYSICS "Build calibrated support mechanics" ON)
option(PRINTER_SLICER_ENABLE_CORE "Build the slicing core when the target runtime supports it" ON)
option(PRINTER_SLICER_ENABLE_THREADS "Use parallel layer processing when available" ON)
set(PRINTER_SLICER_GLM_INCLUDE "" CACHE PATH "Target-independent directory containing glm/vec3.hpp")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(CheckCXXSourceCompiles)

add_library(printer-slicer STATIC system-support.cc slicer.cc sliced-model.cc)
add_library(XOS::PrinterSlicer ALIAS printer-slicer)
target_compile_features(printer-slicer PUBLIC cxx_std_20)
target_include_directories(printer-slicer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(PRINTER_SLICER_GLM_INCLUDE)
    target_include_directories(printer-slicer SYSTEM PUBLIC "${PRINTER_SLICER_GLM_INCLUDE}")
else()
    find_package(glm CONFIG REQUIRED)
    if(TARGET glm::glm-header-only)
        target_link_libraries(printer-slicer PUBLIC glm::glm-header-only)
    else()
        target_link_libraries(printer-slicer PUBLIC glm::glm)
    endif()
endif()
if(MSVC)
    target_compile_options(printer-slicer PRIVATE /utf-8)
endif()
if(WIN32)
    target_compile_definitions(printer-slicer PUBLIC NOMINMAX)
endif()

# Check the target SDK, including cross builds. No target executable is run.
function(printer_slicer_check name file)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/${file}.cc.in")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/${file}.cc.in" source)
    if(EMSCRIPTEN)
        string(APPEND CMAKE_REQUIRED_FLAGS " -fexceptions")
    endif()
    list(APPEND CMAKE_REQUIRED_LIBRARIES ${ARGN})
    unset(${name} CACHE)
    check_cxx_source_compiles("${source}" ${name})
endfunction()

if(PRINTER_SLICER_ENABLE_CORE)
    printer_slicer_check(PRINTER_SLICER_HAS_RUNTIME runtime-check)
endif()
if(PRINTER_SLICER_ENABLE_CORE AND PRINTER_SLICER_HAS_RUNTIME)
    if(EMSCRIPTEN)
        target_compile_options(printer-slicer PUBLIC -fexceptions)
        target_link_options(printer-slicer PUBLIC -fexceptions -sALLOW_MEMORY_GROWTH=1 -sABORTING_MALLOC=0)
    endif()
    if(PRINTER_SLICER_ENABLE_THREADS AND NOT CMAKE_SYSTEM_NAME MATCHES "^(WASI|Generic)$")
        find_package(Threads QUIET)
        if(Threads_FOUND)
            printer_slicer_check(PRINTER_SLICER_HAS_THREADS thread-check Threads::Threads)
            if(PRINTER_SLICER_HAS_THREADS)
                target_link_libraries(printer-slicer PRIVATE Threads::Threads)
                target_compile_definitions(printer-slicer PRIVATE PRINTER_SLICER_HAS_THREADS)
            endif()
        endif()
    endif()
    target_sources(printer-slicer PRIVATE printer-profile.cc support-profile.cc physics/support-mechanics.cc)
    target_sources(printer-slicer PRIVATE
        printer-slicer.cc
        print-host.cc
        hosts/http-print-host.cc
        mesh/mesh-index.cc
        mesh/sample-ridges.cc
        passes/layer-plan/plan-layers.cc
        passes/contours/slice-contours.cc
        geometry/edge-index.cc
        geometry/ring-index.cc
        geometry/scan-line.cc
        passes/infill/hatch-fill.cc
        passes/walls/offset-walls.cc
        passes/walls/trace-thin-ring.cc
        passes/supports/build-supports.cc
        passes/supports/auto-supports.cc
        passes/supports/support-footprint.cc
        passes/supports/support-route.cc
        passes/supports/support-taper.cc
        passes/supports/support-rows.cc
        passes/supports/surface-contacts.cc
        passes/supports/tree-supports.cc
        formats/gcode.cc
        formats/layer-record.cc
        formats/motion-time.cc
        formats/support-contact-check.cc
        formats/support-material.cc
        formats/plan-gcode-paths.cc
        preview/build-preview-mesh.cc
        preview/support-strokes.cc)
    if(PRINTER_SLICER_ENABLE_PHYSICS)
        target_sources(printer-slicer PRIVATE
            physics/web-section-load.cc physics/tree-section-load.cc physics/tree-load-path.cc)
    else()
        target_compile_definitions(printer-slicer PRIVATE PRINTER_SLICER_WITHOUT_PHYSICS)
        target_sources(printer-slicer PRIVATE physics/unavailable.cc)
    endif()
else()
    message(STATUS "Printer slicer core unsupported in this build")
    target_compile_definitions(printer-slicer PRIVATE PRINTER_SLICER_UNSUPPORTED)
    target_sources(printer-slicer PRIVATE unsupported.cc)
endif()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    include(CTest)
    if(BUILD_TESTING)
        add_subdirectory("../../benchmark/printer-slicer" printer-slicer-benchmark)
    endif()
endif()
