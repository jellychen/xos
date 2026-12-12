if(TARGET XCOM::runtime)
    return()
endif()

get_filename_component(_xcom_prefix "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(_xcom_libdir "${_xcom_prefix}/lib")
set(_xcom_runtime "${_xcom_libdir}/${CMAKE_STATIC_LIBRARY_PREFIX}xcom${CMAKE_STATIC_LIBRARY_SUFFIX}")
set(_xcom_loader "${_xcom_libdir}/${CMAKE_STATIC_LIBRARY_PREFIX}dll${CMAKE_STATIC_LIBRARY_SUFFIX}")
if(NOT EXISTS "${_xcom_runtime}" OR NOT EXISTS "${_xcom_loader}")
    set(XCOM_FOUND FALSE)
    set(XCOM_NOT_FOUND_MESSAGE "The installed XCOM SDK has no host libraries for this toolchain.")
    return()
endif()

if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Emscripten|WASI|Generic)$")
    find_package(Threads QUIET)
endif()

set(_xcom_idl "${_xcom_prefix}/bin/xcom_idl${CMAKE_EXECUTABLE_SUFFIX}")
if(NOT CMAKE_CROSSCOMPILING AND EXISTS "${_xcom_idl}")
    add_executable(XCOM::idl IMPORTED)
    set_target_properties(XCOM::idl PROPERTIES IMPORTED_LOCATION "${_xcom_idl}")
endif()
unset(_xcom_idl)

add_library(XCOM::sdk INTERFACE IMPORTED)
set_target_properties(XCOM::sdk PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${_xcom_prefix}/include"
    INTERFACE_COMPILE_FEATURES cxx_std_20)
if(TARGET Threads::Threads)
    target_link_libraries(XCOM::sdk INTERFACE Threads::Threads)
endif()

add_library(XCOM::loader STATIC IMPORTED)
set_target_properties(XCOM::loader PROPERTIES IMPORTED_LOCATION "${_xcom_loader}")
set(XCOM_HAS_NATIVE_LOADER 1)
if(EXISTS "${_xcom_prefix}/share/xcom/loader.lua")
    file(STRINGS "${_xcom_prefix}/share/xcom/loader.lua" _xcom_feature LIMIT_COUNT 1)
    string(REGEX MATCH "[01]$" XCOM_HAS_NATIVE_LOADER "${_xcom_feature}")
    unset(_xcom_feature)
elseif(CMAKE_SYSTEM_NAME MATCHES "^(Emscripten|WASI|Generic)$")
    set(XCOM_HAS_NATIVE_LOADER 0)
endif()
if(XCOM_HAS_NATIVE_LOADER)
    if(CMAKE_DL_LIBS)
        target_link_libraries(XCOM::loader INTERFACE ${CMAKE_DL_LIBS})
    elseif(ANDROID OR OHOS OR CMAKE_SYSTEM_NAME MATCHES "^(Android|Wear[ -]?OS|OHOS|OpenHarmony|HarmonyOS)$")
        target_link_libraries(XCOM::loader INTERFACE dl)
    endif()
endif()

add_library(XCOM::runtime STATIC IMPORTED)
set_target_properties(XCOM::runtime PROPERTIES
    IMPORTED_LOCATION "${_xcom_runtime}"
    XCOM_HAS_NATIVE_LOADER "${XCOM_HAS_NATIVE_LOADER}"
    INTERFACE_LINK_LIBRARIES "XCOM::sdk;XCOM::loader")

unset(_xcom_loader)
unset(_xcom_runtime)
unset(_xcom_libdir)
unset(_xcom_prefix)
