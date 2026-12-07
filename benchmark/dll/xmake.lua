if is_plat("windows", "mingw", "linux", "macosx") then
    target("dll_export_bench")
        set_kind("binary")
        set_default(false)
        add_deps("dll")
        add_files("export-benchmark.cc")
    target_end()

    target("dll_fixture")
        set_kind("shared")
        set_default(false)
        add_files("tests/fixture.cc")
        if is_plat("windows", "mingw") then
            add_files("tests/fixture.def")
        elseif is_plat("linux") then
            set_symbols("hidden")
            add_shflags("-Wl,--hash-style=gnu",
                "-Wl,--version-script=" .. path.join(os.scriptdir(), "tests", "versions.map"),
                {force = true})
        elseif is_plat("macosx") then
            set_symbols("hidden")
        end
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

-- Exercise the no-loader backend on the host even when the target has a native loader.
if is_plat("windows", "mingw", "linux", "macosx", "bsd") then
    target("dll_unsupported_tests")
        set_kind("binary")
        set_default(false)
        add_includedirs("../..")
        add_defines("XOS_DLL_NO_NATIVE_LOADER")
        add_files("tests/unsupported-tests.cc",
                  "../../components/dll/library.cc", "../../components/dll/backend/unsupported.cc",
                  "../../components/dll/system-support.cc")
        add_tests("dll_unsupported", {timeout = 20})
    target_end()
end

if is_plat("macosx") then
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
