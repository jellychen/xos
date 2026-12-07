cmake_minimum_required(VERSION 3.21)
project(XOSTorrent VERSION 0.1.0 LANGUAGES CXX)

find_package(Threads REQUIRED)

add_library(xos_torrent STATIC
    bencode.cc
    client.cc
    digest.cc
    job.cc
    metainfo.cc
    peer-transfer.cc
    session.cc
    socket.cc
    source.cc
    storage.cc
    swarm.cc
    tracker.cc
    transfer.cc
    wire.cc
)
add_library(XOS::torrent ALIAS xos_torrent)
set_target_properties(xos_torrent PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
target_compile_features(xos_torrent PUBLIC cxx_std_20)
target_include_directories(xos_torrent PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(xos_torrent PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(xos_torrent PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0600)
    target_link_libraries(xos_torrent PRIVATE ws2_32)
endif()

option(XOS_TORRENT_BUILD_TESTS "Run the local BitTorrent integration tests" OFF)
if(XOS_TORRENT_BUILD_TESTS)
    enable_testing()
    add_executable(torrent_tests ../../benchmark/torrent/torrent-tests.cc)
    target_link_libraries(torrent_tests PRIVATE XOS::torrent)
    if(MSVC)
        target_compile_options(torrent_tests PRIVATE /utf-8)
    endif()
    add_test(NAME torrent COMMAND torrent_tests)
    set_tests_properties(torrent PROPERTIES TIMEOUT 90)
endif()
