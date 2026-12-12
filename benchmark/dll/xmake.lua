local platform = XOS_DLL_TARGET
local full = platform.enumeration and platform.tools
local posix = platform.native and (not platform.enumeration or is_plat("linux", "macosx"))

if full or posix then
    target("dll_fixture")
        set_kind("shared")
        set_default(false)
        add_files("tests/fixture.cc")
        if is_plat("windows", "mingw") then
            add_files("tests/fixture.def")
        elseif is_plat("android") then
            set_runtimes("c++_shared")
        elseif is_plat("linux") then
            set_symbols("hidden")
            add_shflags("-Wl,--hash-style=gnu",
                "-Wl,--version-script=" .. path.join(os.scriptdir(), "tests", "versions.map"),
                {force = true})
        elseif is_plat("macosx") then
            set_symbols("hidden")
        end
    target_end()
end

if full then
    target("dll_export_bench")
        set_kind("binary")
        set_default(false)
        add_deps("dll")
        add_files("export-benchmark.cc")
    target_end()

    target("dll_tests")
        set_kind("binary")
        set_default(false)
        add_deps("dll")
        add_deps("dll_fixture", {inherit = false})
        add_files("tests/dll-tests.cc")
        if is_plat("linux") then
            add_syslinks("pthread")
        end
        add_tests("dll", {timeout = 20})
        on_test(function (target)
            return os.execv(path.absolute(target:targetfile()),
                            {path.absolute(target:dep("dll_fixture"):targetfile())}) == 0
        end)
    target_end()
end

-- Also exercise the loader-only path on hosts with a full export reader.
if posix then
    target("dll_posix_tests")
        set_kind("binary")
        set_default(false)
        add_deps("dll_fixture", {inherit = false})
        add_files("tests/posix-tests.cc")
        if platform.enumeration then
            add_includedirs("../..")
            add_defines("XOS_DLL_NO_EXPORT_ENUMERATION")
            add_files("../../components/dll/library.cc", "../../components/dll/system-support.cc",
                      "../../components/dll/backend/posix.cc", "../../components/dll/backend/unsupported.cc")
            if platform.link_dl then
                add_syslinks("dl")
            end
        else
            add_deps("dll")
        end
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
        if platform.tools then
            add_tests("dll_posix", {timeout = 20})
            on_test(function (target)
                return os.execv(path.absolute(target:targetfile()),
                                {path.absolute(target:dep("dll_fixture"):targetfile())}) == 0
            end)
        end
    target_end()
end

if platform.tools or not platform.native then
    target("dll_unsupported_tests")
        set_kind("binary")
        set_default(false)
        add_files("tests/unsupported-tests.cc")
        if platform.native then
            add_includedirs("../..")
            add_defines("XOS_DLL_NO_NATIVE_LOADER")
            add_files("../../components/dll/library.cc", "../../components/dll/backend/unsupported.cc",
                      "../../components/dll/system-support.cc")
        else
            add_deps("dll")
        end
        if platform.wasm then
            local wasi = platform.name == "wasi"
            local runner = path.join(os.scriptdir(), "../mimalloc/run-wasi.mjs")
            set_exceptions("no-cxx")
            set_extension(wasi and ".wasm" or ".js")
            if not wasi then
                add_ldflags("-sENVIRONMENT=node", {force = true})
            end
            add_tests("dll_unsupported", {timeout = 20})
            on_test(function (target)
                local args = {path.absolute(target:targetfile())}
                if wasi then
                    table.insert(args, 1, runner)
                end
                return os.execv("node", args) == 0
            end)
        elseif platform.tools or (platform.name == "generic" and get_config("arch") == os.arch()) then
            add_tests("dll_unsupported", {timeout = 20})
        end
    target_end()
end

if full and is_plat("macosx") then
    target("dll_replacement_fixture")
        set_kind("shared")
        set_default(false)
        add_files("tests/replacement.cc")
    target_end()

    target("dll_replacement_tests")
        set_kind("binary")
        set_default(false)
        add_deps("dll")
        add_deps("dll_fixture", "dll_replacement_fixture", {inherit = false})
        add_files("tests/replacement-tests.cc")
        add_tests("dll_replacement", {timeout = 20})
        on_test(function (target)
            local scratch = os.tmpfile()
            os.mkdir(scratch)
            local code = os.execv(path.absolute(target:targetfile()),
                {path.absolute(target:dep("dll_fixture"):targetfile()),
                 path.absolute(target:dep("dll_replacement_fixture"):targetfile()), scratch})
            os.rm(scratch)
            return code == 0
        end)
    target_end()
end
