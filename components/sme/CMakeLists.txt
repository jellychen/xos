cmake_minimum_required(VERSION 3.20)
project(sme LANGUAGES CXX)

add_library(sme STATIC
    loan.cc port.cc sample.cc service.cc session.cc types.cc wait-set.cc
    platform/system.cc platform/posix/region.cc platform/windows/region.cc
    platform/portable/region.cc platform/apple/wait.cc platform/linux/wait.cc
    platform/posix/wait.cc platform/windows/wait.cc platform/portable/wait.cc)
add_library(XOS::Sme ALIAS sme)
set_target_properties(sme PROPERTIES EXPORT_NAME Sme)
target_compile_features(sme PUBLIC cxx_std_20)
target_include_directories(sme PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>"
                                        "$<INSTALL_INTERFACE:include>")
if(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(sme PUBLIC Threads::Threads)
endif()

install(TARGETS sme EXPORT XOSSmeTargets ARCHIVE DESTINATION lib)
install(FILES sme.h port.h loan.h sample.h message.h types.h result.h service.h options.h peer.h wait-set.h
        DESTINATION include/sme)
install(EXPORT XOSSmeTargets NAMESPACE XOS:: DESTINATION lib/cmake/XOSSme)
install(FILES XOSSmeConfig.cmake DESTINATION lib/cmake/XOSSme)
option(XOS_SME_TESTS "Build SME verification programs from the repository" OFF)
if(XOS_SME_TESTS)
    enable_testing()
    add_subdirectory(../../benchmark/sme benchmark)
endif()
