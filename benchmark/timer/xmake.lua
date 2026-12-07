if is_plat("macosx", "linux", "windows", "mingw") then
    local timer_target = has_config("timer_only") and "timer" or "common"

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
