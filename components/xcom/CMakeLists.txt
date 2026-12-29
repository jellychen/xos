cmake_minimum_required(VERSION 3.16)
project(xcom LANGUAGES CXX)

add_library(xcom_sdk INTERFACE)
add_library(XCOM::sdk ALIAS xcom_sdk)
target_include_directories(xcom_sdk INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_features(xcom_sdk INTERFACE cxx_std_20)

set(XCOM_HAS_NATIVE_LOADER 0)
set(_xcom_dl_libs "${CMAKE_DL_LIBS}")
if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Emscripten|WASI|Generic)$")
    include(CheckCXXSourceCompiles)
    if(WIN32 AND NOT CYGWIN)
        check_cxx_source_compiles([=[
            #include <windows.h>
            #include <psapi.h>
            int main() {
                HMODULE image = LoadLibraryExW(L"", nullptr,
                    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                MODULEINFO info{};
                K32GetModuleInformation(GetCurrentProcess(), image, &info, sizeof(info));
                GetProcAddress(image, "XComGetModule");
                return FreeLibrary(image);
            }
        ]=] XCOM_HAS_WIN32_LOADER)
        if(XCOM_HAS_WIN32_LOADER)
            set(XCOM_HAS_NATIVE_LOADER 1)
        endif()
    elseif(APPLE OR ANDROID OR OHOS OR CYGWIN OR
           CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|Wear[ -]?OS|OHOS|OpenHarmony|HarmonyOS|FreeBSD|NetBSD|OpenBSD|DragonFly([ -]?BSD)?|BSD|SunOS|Solaris|AIX|Haiku|CYGWIN|Cygwin)$")
        if(NOT _xcom_dl_libs AND (ANDROID OR OHOS OR CMAKE_SYSTEM_NAME MATCHES "^(Android|Wear[ -]?OS|OHOS|OpenHarmony|HarmonyOS)$"))
            set(_xcom_dl_libs dl)
        endif()
        include(CMakePushCheckState)
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_LIBRARIES "${_xcom_dl_libs}")
        check_cxx_source_compiles([=[
            #include <dlfcn.h>
            int main() {
                void* handle = dlopen(nullptr, RTLD_NOW);
                dlsym(handle, "XComGetModule");
                dlerror();
                return dlclose(handle);
            }
        ]=] XCOM_HAS_DLOPEN)
        if(XCOM_HAS_DLOPEN AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID AND NOT OHOS)
            set(CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE)
            check_cxx_source_compiles([=[
                #include <dlfcn.h>
                #include <link.h>
                static int visit(dl_phdr_info*, size_t, void*) { return 0; }
                int main() {
                    link_map* map = nullptr;
                    int status = dlinfo(dlopen(nullptr, RTLD_NOW), RTLD_DI_LINKMAP, &map);
                    return status || !map->l_ld || dl_iterate_phdr(visit, nullptr);
                }
            ]=] XCOM_HAS_ELF_INSPECTION)
        endif()
        cmake_pop_check_state()
        if(XCOM_HAS_DLOPEN)
            set(XCOM_HAS_NATIVE_LOADER 1)
        endif()
    endif()
    find_package(Threads QUIET)
    if(Threads_FOUND)
        target_link_libraries(xcom_sdk INTERFACE Threads::Threads)
    endif()
endif()

add_library(xcom_loader STATIC ../dll/library.cc ../dll/system-support.cc)
add_library(XCOM::loader ALIAS xcom_loader)
target_link_libraries(xcom_loader PUBLIC XCOM::sdk)
set(_backend "${CMAKE_CURRENT_SOURCE_DIR}/../dll/backend")
if(NOT XCOM_HAS_NATIVE_LOADER)
    target_sources(xcom_loader PRIVATE ${_backend}/unsupported.cc)
    target_compile_definitions(xcom_loader PRIVATE XOS_DLL_NO_NATIVE_LOADER)
elseif(WIN32 AND NOT CYGWIN)
    target_sources(xcom_loader PRIVATE ${_backend}/windows.cc)
else()
    target_sources(xcom_loader PRIVATE ${_backend}/posix.cc)
    if(APPLE)
        target_sources(xcom_loader PRIVATE ${_backend}/darwin-image.cc ${_backend}/exports-macho.cc)
        target_compile_options(xcom_loader PRIVATE -fblocks)
    elseif(XCOM_HAS_ELF_INSPECTION AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID AND NOT OHOS)
        target_sources(xcom_loader PRIVATE ${_backend}/exports-elf.cc)
        target_compile_definitions(xcom_loader PRIVATE _GNU_SOURCE)
    else()
        # dlsym is sufficient for the stable XCOM entry point on other POSIX targets.
        target_sources(xcom_loader PRIVATE ${_backend}/unsupported.cc)
        target_compile_definitions(xcom_loader PRIVATE XOS_DLL_NO_EXPORT_ENUMERATION)
    endif()
    if(_xcom_dl_libs)
        target_link_libraries(xcom_loader PUBLIC ${_xcom_dl_libs})
    endif()
endif()

add_library(xcom STATIC loader.cc registry.cc registry-service.cc system-support.cc)
add_library(XCOM::runtime ALIAS xcom)
target_link_libraries(xcom PUBLIC XCOM::sdk XCOM::loader)
set_property(TARGET xcom PROPERTY XCOM_HAS_NATIVE_LOADER "${XCOM_HAS_NATIVE_LOADER}")
set_target_properties(xcom xcom_loader PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(CMAKE_SYSTEM_NAME MATCHES "^(Emscripten|WASI)$")
    target_compile_options(xcom_loader PRIVATE -fno-exceptions)
    target_compile_options(xcom PRIVATE -fno-exceptions)
endif()

option(XCOM_BUILD_TOOLS "Build the native xcom_idl and xcom_inspect utilities" OFF)
if(XCOM_BUILD_TOOLS)
    add_executable(xcom_idl tools/idl-main.cc tools/interface-spec.cc tools/generate.cc
        tools/project.cc tools/tool-files.cc ../../common/json/parser.cc ../../common/types/value.cc
        ../../common/uuid/uuid.cc ../../common/uuid/name.cc ../../common/uuid/value.cc
        ../../common/numerics/secure-random.cc)
    add_executable(XCOM::idl ALIAS xcom_idl)
    target_link_libraries(xcom_idl PRIVATE XCOM::sdk)
    add_executable(xcom_inspect tools/inspect.cc ../../common/json/writer.cc
        ../../common/strings/utf8.cc ../../common/types/value.cc)
    target_link_libraries(xcom_inspect PRIVATE XCOM::runtime)
    if(MSVC)
        target_compile_options(xcom_idl PRIVATE /utf-8)
        target_compile_options(xcom_inspect PRIVATE /utf-8)
    endif()
    if(WIN32 AND NOT CYGWIN)
        target_compile_definitions(xcom_idl PRIVATE NOMINMAX)
        target_link_libraries(xcom_idl PRIVATE bcrypt)
    endif()
    if(MINGW)
        target_link_options(xcom_idl PRIVATE -municode)
        target_link_options(xcom_inspect PRIVATE -municode)
    endif()
endif()

# A standalone build installs the same SDK layout as xmake. Embedded builds own their install rules.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set_target_properties(xcom_loader PROPERTIES OUTPUT_NAME dll)
    install(TARGETS xcom xcom_loader ARCHIVE DESTINATION lib)
    install(FILES abi.h atomic-xcom-ptr.h class-descriptor.h class-info.h component.h factory.h
        id.h implements.h interface-id.h interface-ops.h interface-view.h interface.h loader.h
        interface-layout.h method-table.h module-image.h
        module-descriptor.h registry.h status.h supports.h synchronized-implements.h
        system-support.h thread-model.h xcom-ptr.h xcom.h DESTINATION include/components/xcom)
    install(FILES ../dll/error.h ../dll/export.h ../dll/library.h ../dll/system-support.h
        DESTINATION include/components/dll)
    install(FILES ../../common/types/result.h ../../common/types/system-support.h
        DESTINATION include/common/types)
    install(FILES XCOMConfig.cmake DESTINATION lib/cmake/XCOM)
    configure_file(loader.lua.in loader.lua)
    install(FILES sdk-import.lua ../dll/targets.lua "${CMAKE_CURRENT_BINARY_DIR}/loader.lua"
        DESTINATION share/xcom)
    install(DIRECTORY starter DESTINATION share/xcom)
    if(XCOM_BUILD_TOOLS)
        install(TARGETS xcom_idl xcom_inspect RUNTIME DESTINATION bin)
        install(FILES ../../common/json/nlohmann/LICENSE.MIT DESTINATION share/xcom/licenses/nlohmann-json)
    endif()
endif()
