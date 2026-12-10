add_executable(printer_slicer_tests printer-slicer-tests.cc)
target_link_libraries(printer_slicer_tests PRIVATE XOS::PrinterSlicer)
add_test(NAME printer-slicer.geometry COMMAND printer_slicer_tests)
set_tests_properties(printer-slicer.geometry PROPERTIES TIMEOUT 60)

add_executable(printer_slicer_auto_support auto-support-tests.cc)
target_link_libraries(printer_slicer_auto_support PRIVATE XOS::PrinterSlicer)
add_test(NAME printer-slicer.auto-support COMMAND printer_slicer_auto_support)
set_tests_properties(printer-slicer.auto-support PROPERTIES TIMEOUT 60)

add_executable(printer_slicer_benchmark printer-slicer-benchmark.cc)
target_link_libraries(printer_slicer_benchmark PRIVATE XOS::PrinterSlicer)

add_executable(printer_slicer_quality printer-slicer-quality.cc)
target_link_libraries(printer_slicer_quality PRIVATE XOS::PrinterSlicer)
add_test(NAME printer-slicer.quality COMMAND printer_slicer_quality)
set_tests_properties(printer-slicer.quality PROPERTIES TIMEOUT 60)

add_executable(printer_slicer_comparison printer-slicer-comparison.cc)
target_link_libraries(printer_slicer_comparison PRIVATE XOS::PrinterSlicer)
