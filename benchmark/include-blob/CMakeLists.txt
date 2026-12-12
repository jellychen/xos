cmake_minimum_required(VERSION 3.20)
project(XosIncludeBlobTests LANGUAGES CXX)

include(CTest)
include(../../components/include-blob/IncludeBlob.cmake)

add_executable(include_blob_tests include-blob-tests.cc other-translation-unit.cc)
xos_include_blob(include_blob_tests all-bytes.bin ALIGNMENT 128)
xos_include_blob(include_blob_tests HelloBlob "hello blob.txt" PORTABLE)
xos_include_blob(include_blob_tests empty.bin)
add_test(NAME include-blob COMMAND include_blob_tests)

add_executable(include_blob_unsupported_tests unsupported-tests.cc)
target_compile_definitions(include_blob_unsupported_tests PRIVATE XOS_INCLUDE_BLOB_DISABLED)
xos_include_blob(include_blob_unsupported_tests all-bytes.bin)
xos_include_blob(include_blob_unsupported_tests empty.bin PORTABLE)
add_test(NAME include-blob-unsupported COMMAND include_blob_unsupported_tests)
