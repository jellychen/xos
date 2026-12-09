cmake_minimum_required(VERSION 3.16)
project(xcom_starter LANGUAGES CXX)

find_package(XCOM CONFIG REQUIRED HINTS "$ENV{XCOM_SDK}")

add_library(plugin SHARED plugin.cc)
target_link_libraries(plugin PRIVATE XCOM::sdk)
set_target_properties(plugin PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
if(WIN32)
    target_sources(plugin PRIVATE plugin.def)
endif()

add_executable(host host.cc)
target_link_libraries(host PRIVATE XCOM::runtime)
add_dependencies(host plugin)
if(MINGW)
    target_link_options(host PRIVATE -municode)
endif()

enable_testing()
add_test(NAME xcom_starter COMMAND host "$<TARGET_FILE:plugin>")
