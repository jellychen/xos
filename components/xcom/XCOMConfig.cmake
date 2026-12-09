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

include(CMakeFindDependencyMacro)
find_dependency(Threads)

add_library(XCOM::sdk INTERFACE IMPORTED)
set_target_properties(XCOM::sdk PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${_xcom_prefix}/include"
    INTERFACE_COMPILE_FEATURES cxx_std_20
    INTERFACE_LINK_LIBRARIES Threads::Threads)

add_library(XCOM::loader STATIC IMPORTED)
set_target_properties(XCOM::loader PROPERTIES
    IMPORTED_LOCATION "${_xcom_loader}"
    INTERFACE_LINK_LIBRARIES "${CMAKE_DL_LIBS}")

add_library(XCOM::runtime STATIC IMPORTED)
set_target_properties(XCOM::runtime PROPERTIES
    IMPORTED_LOCATION "${_xcom_runtime}"
    INTERFACE_LINK_LIBRARIES "XCOM::sdk;XCOM::loader")

unset(_xcom_loader)
unset(_xcom_runtime)
unset(_xcom_libdir)
unset(_xcom_prefix)
