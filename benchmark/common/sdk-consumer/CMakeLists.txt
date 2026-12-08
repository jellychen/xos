cmake_minimum_required(VERSION 3.20)
project(CommonSdkConsumer LANGUAGES CXX)

find_package(XOSCommon CONFIG REQUIRED PATHS "${COMMON_SDK}"
    NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
add_executable(common_sdk_consumer main.cc)
target_link_libraries(common_sdk_consumer PRIVATE XOS::Common)
enable_testing()
add_test(NAME common_sdk_consumer COMMAND common_sdk_consumer)

# Compile each Common public header with the SDK's declared usage requirements.
add_library(common_sdk_headers OBJECT)
target_link_libraries(common_sdk_headers PRIVATE XOS::Common)
add_dependencies(common_sdk_consumer common_sdk_headers)
get_target_property(common_headers XOS::Common INTERFACE_INCLUDE_DIRECTORIES)
file(GLOB_RECURSE headers RELATIVE "${common_headers}"
    "${common_headers}/common/*.h" "${common_headers}/common/*.hpp")
list(FILTER headers EXCLUDE REGEX "^common/[^/]+/internal/")
list(FILTER headers EXCLUDE REGEX "^common/(diagnostics/symbolizer|platform)/")
foreach(header IN LISTS headers)
    string(MD5 identifier "${header}")
    set(source "${CMAKE_CURRENT_BINARY_DIR}/headers/${identifier}.cc")
    file(GENERATE OUTPUT "${source}" CONTENT "#include <${header}>\n")
    target_sources(common_sdk_headers PRIVATE "${source}")
endforeach()
