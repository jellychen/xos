if(NOT PRINTER_SLICER_ENABLE_CORE OR NOT PRINTER_SLICER_HAS_RUNTIME)
    add_executable(printer_slicer_unsupported unsupported-tests.cc)
    target_link_libraries(printer_slicer_unsupported PRIVATE XOS::PrinterSlicer)
    add_test(NAME printer-slicer.unsupported COMMAND printer_slicer_unsupported)
    return()
endif()

add_executable(printer_slicer_simple simple-api-tests.cc)
target_link_libraries(printer_slicer_simple PRIVATE XOS::PrinterSlicer)
add_test(NAME printer-slicer.simple COMMAND printer_slicer_simple)
set_tests_properties(printer-slicer.simple PROPERTIES TIMEOUT 60)

add_executable(printer_slicer_tests printer-slicer-tests.cc)
target_link_libraries(printer_slicer_tests PRIVATE XOS::PrinterSlicer)
add_test(NAME printer-slicer.geometry COMMAND printer_slicer_tests)
set_tests_properties(printer-slicer.geometry PROPERTIES TIMEOUT 60)

add_executable(printer_slicer_profiles printer-profile-tests.cc)
target_link_libraries(printer_slicer_profiles PRIVATE XOS::PrinterSlicer)
add_test(NAME printer-slicer.profiles COMMAND printer_slicer_profiles)
set_tests_properties(printer-slicer.profiles PROPERTIES TIMEOUT 60)

add_executable(printer_slicer_model_data model-data-tests.cc)
target_link_libraries(printer_slicer_model_data PRIVATE XOS::PrinterSlicer)
add_test(NAME printer-slicer.model-data COMMAND printer_slicer_model_data)
set_tests_properties(printer-slicer.model-data PROPERTIES TIMEOUT 60)

add_executable(printer_slicer_auto_support auto-support-tests.cc)
target_link_libraries(printer_slicer_auto_support PRIVATE XOS::PrinterSlicer)
add_test(NAME printer-slicer.auto-support COMMAND printer_slicer_auto_support)
set_tests_properties(printer-slicer.auto-support PROPERTIES TIMEOUT 60)

add_executable(printer_slicer_tree_physics tree-physics-tests.cc)
target_link_libraries(printer_slicer_tree_physics PRIVATE XOS::PrinterSlicer)
add_test(NAME printer-slicer.tree-physics COMMAND printer_slicer_tree_physics)
set_tests_properties(printer-slicer.tree-physics PROPERTIES TIMEOUT 60)

add_executable(printer_slicer_benchmark printer-slicer-benchmark.cc)
target_link_libraries(printer_slicer_benchmark PRIVATE XOS::PrinterSlicer)

add_executable(printer_slicer_quality printer-slicer-quality.cc)
target_link_libraries(printer_slicer_quality PRIVATE XOS::PrinterSlicer)
add_test(NAME printer-slicer.quality COMMAND printer_slicer_quality)
set_tests_properties(printer-slicer.quality PROPERTIES TIMEOUT 60)

add_executable(printer_slicer_comparison printer-slicer-comparison.cc)
target_link_libraries(printer_slicer_comparison PRIVATE XOS::PrinterSlicer)

add_executable(printer_slicer_corpus corpus.cc)
target_link_libraries(printer_slicer_corpus PRIVATE XOS::PrinterSlicer)

find_package(Python3 3.10 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME printer-slicer.corpus
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/verify-corpus.py"
            $<TARGET_FILE:printer_slicer_corpus>)
    set_tests_properties(printer-slicer.corpus PROPERTIES TIMEOUT 60)
    if(PRINTER_SLICER_ENABLE_PHYSICS)
        set(taper_exporter $<TARGET_FILE:printer_slicer_auto_support>
            $<TARGET_FILE:printer_slicer_tree_physics>)
    endif()
    add_test(NAME printer-slicer.motion-replay
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/verify-motion.py"
            $<TARGET_FILE:printer_slicer_comparison> ${taper_exporter})
    set_tests_properties(printer-slicer.motion-replay PROPERTIES TIMEOUT 60)
endif()
