cmake_minimum_required(VERSION 3.20)
project(profile LANGUAGES CXX)
find_package(XOSUI CONFIG REQUIRED)
add_executable(profile main.cc)
if(XOS_UI_CHECK_HEADERS)
    target_sources(profile PRIVATE "${XOS_UI_CHECK_HEADERS}")
endif()
target_link_libraries(profile PRIVATE XOS::UI)
xos_ui_deploy_runtime(profile)
set_target_properties(profile PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
if(MSVC)
    target_compile_options(profile PRIVATE /utf-8)
endif()
add_custom_command(TARGET profile POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:profile>/../share/nxr-ui/quick-start"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/profile.xml"
        "$<TARGET_FILE_DIR:profile>/../share/nxr-ui/quick-start/profile.xml"
    VERBATIM)

enable_testing()
add_test(NAME profile-code COMMAND profile --check)
add_test(NAME profile-xml COMMAND profile --check --xml)
get_target_property(loader XOS::UI XOS_UI_WEBVIEW2_LOADER)
if(loader)
    add_test(NAME profile-webview2-loader COMMAND "${CMAKE_COMMAND}" -E compare_files
        "${loader}" "$<TARGET_FILE_DIR:profile>/WebView2Loader.dll")
endif()
