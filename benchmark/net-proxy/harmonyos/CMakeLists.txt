cmake_minimum_required(VERSION 3.22)
project(xos_net_proxy_smoke LANGUAGES CXX)

get_filename_component(project_root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(net_proxy "${project_root}/components/net-proxy")
add_library(xos_net_proxy_smoke SHARED
    probe-napi.cc ../udp-probe.cc
    "${net_proxy}/tun/packet-device.cc"
    "${net_proxy}/tun/virtual-network.cc"
    "${net_proxy}/tun/async-virtual-network.cc"
    "${net_proxy}/tun/packet-event-queue.cc"
    "${net_proxy}/tun/posix-device.cc"
    "${net_proxy}/tun/network-unsupported.cc"
)
target_compile_features(xos_net_proxy_smoke PRIVATE cxx_std_20)
target_include_directories(xos_net_proxy_smoke PRIVATE "${project_root}" "${project_root}/components")
target_link_libraries(xos_net_proxy_smoke PRIVATE libace_napi.z.so)
