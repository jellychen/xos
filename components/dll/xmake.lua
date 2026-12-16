if os.projectdir() == os.scriptdir() then
    set_project("dll")
end

includes("targets.lua")
local platform = XOS_DLL_TARGET

-- Check the target SDK without running an executable on the build host.
local probe_posix = platform.native and platform.name ~= "windows"
if platform.name == "windows" then
    option("xos_dll_has_win32")
        set_showmenu(false)
        add_cxxsnippets("win32_loader", [[
            #include <windows.h>
            #include <psapi.h>
            int main() {
                HMODULE image = LoadLibraryExW(L"", nullptr,
                    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                MODULEINFO info{};
                K32GetModuleInformation(GetCurrentProcess(), image, &info, sizeof(info));
                GetProcAddress(image, "DllAdd");
                return FreeLibrary(image);
            }
        ]])
    option_end()
    if not has_config("xos_dll_has_win32") then
        platform.native = false
        platform.static_plugin = true
    end
elseif probe_posix then
    option("xos_dll_has_dlopen")
        set_showmenu(false)
        add_cxxsnippets("dlopen", [[
            #include <dlfcn.h>
            int main() {
                void* handle = dlopen(nullptr, RTLD_NOW);
                dlsym(handle, "DllAdd");
                dlerror();
                return dlclose(handle);
            }
        ]])
        if platform.link_dl then
            add_syslinks("dl")
        end
    option_end()
    if not has_config("xos_dll_has_dlopen") then
        platform.native = false
        platform.link_dl = false
        platform.static_plugin = true
    end
end

-- Some Linux SDKs provide dlopen but lack the loaded-image inspection APIs.
if platform.name == "linux" then
    option("xos_dll_has_elf")
        set_showmenu(false)
        add_defines("_GNU_SOURCE")
        add_syslinks("dl")
        add_cxxsnippets("elf", [[
            #include <dlfcn.h>
            #include <link.h>
            static int visit(dl_phdr_info*, size_t, void*) { return 0; }
            int main() {
                link_map* map = nullptr;
                int status = dlinfo(dlopen(nullptr, RTLD_NOW), RTLD_DI_LINKMAP, &map);
                return status || !map->l_ld || dl_iterate_phdr(visit, nullptr);
            }
        ]])
    option_end()
end
platform.enumeration = platform.native and (platform.name == "windows" or platform.apple or
    (platform.name == "linux" and has_config("xos_dll_has_elf")))

target("dll")
    set_languages("cxx20")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/dll"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind(XOS_POCKET_SHARED and "shared" or "static")
    add_includedirs("../..", {public = true})
    add_headerfiles("(error.h)", "(export.h)", "(library.h)", {prefixdir = "components/dll"})
    add_headerfiles("../../common/types/(result.h)", {prefixdir = "common/types"})
    add_files("library.cc")

    if platform.name == "windows" then
        add_options("xos_dll_has_win32")
    elseif probe_posix then
        add_options("xos_dll_has_dlopen")
    end
    if platform.name == "linux" then
        add_options("xos_dll_has_elf")
    end
    if not platform.native then
        add_files("backend/unsupported.cc")
        add_defines("XOS_DLL_NO_NATIVE_LOADER")
        set_exceptions("no-cxx")
    elseif platform.name == "windows" then
        add_files("backend/windows.cc")
    elseif platform.apple then
        add_files("backend/posix.cc", "backend/darwin-image.cc", "backend/exports-macho.cc")
        add_cxxflags("-fblocks")
    elseif platform.enumeration then
        add_files("backend/posix.cc", "backend/exports-elf.cc")
        add_defines("_GNU_SOURCE")
    else
        add_defines("XOS_DLL_NO_EXPORT_ENUMERATION")
        add_files("backend/posix.cc", "backend/unsupported.cc")
    end
    if platform.link_dl then
        add_syslinks("dl", {public = true})
    end
    if platform.mobile then
        add_cxflags("-fPIC")
    end
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
target_end()
