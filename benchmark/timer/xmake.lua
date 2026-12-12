local timer_target = has_config("timer_only") and "timer" or "common"

if is_plat("macosx", "linux", "windows", "mingw") then
    target("timer_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps(timer_target)
        add_files("timer-tests.cc")
        add_tests("timer")
    target_end()

    target("timer_benchmark")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps(timer_target)
        add_files("timer-benchmark.cc")
    target_end()
end

if has_config("timer_only") then
    local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
        get_config("toolchain"))
    target("timer_portable_tests")
        set_kind("binary")
        set_default(false)
        add_deps(timer_target)
        add_files("timer-portable.cc")
        if platform.system == "wasi" then
            set_filename("timer_portable_tests.wasm")
        elseif platform.system == "emscripten" then
            set_filename("timer_portable_tests.js")
        end
        add_tests("timer_portable")
    target_end()
end
