cmake_minimum_required(VERSION 3.20)
project(XosPrinterSlicer LANGUAGES CXX)

find_package(glm CONFIG REQUIRED)

add_library(printer-slicer STATIC
    printer-slicer.cc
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
    passes/supports/support-rows.cc
    passes/supports/surface-contacts.cc
    passes/supports/tree-supports.cc
    passes/supports/tree-section-load.cc
    formats/gcode.cc
    formats/motion-time.cc
    formats/support-contact-check.cc
    formats/support-material.cc
    formats/plan-gcode-paths.cc
    preview/build-preview-mesh.cc)
add_library(XOS::PrinterSlicer ALIAS printer-slicer)
target_compile_features(printer-slicer PUBLIC cxx_std_20)
target_include_directories(printer-slicer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(TARGET glm::glm-header-only)
    target_link_libraries(printer-slicer PUBLIC glm::glm-header-only)
else()
    target_link_libraries(printer-slicer PUBLIC glm::glm)
endif()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "WASI" AND NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    find_package(Threads REQUIRED)
    target_link_libraries(printer-slicer PRIVATE Threads::Threads)
endif()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    include(CTest)
    if(BUILD_TESTING)
        add_subdirectory("../../benchmark/printer-slicer" printer-slicer-benchmark)
    endif()
endif()
