if is_plat("macosx", "linux", "windows", "mingw") then
    target("ipc_bench")
        set_kind("binary")
        set_default(false)
        add_deps("ipc", "common")
        set_exceptions("cxx")
        add_files("ipc-bench.cc")
        if is_plat("mingw") then
            add_ldflags("-municode", {force = true})
        end
    target_end()

    target("ipc_tests")
        set_kind("binary")
        set_default(false)
        add_deps("ipc", "common")
        set_exceptions("cxx")
        add_files("ipc-tests.cc")
        add_tests("ipc", {timeout = 30})
    target_end()

    target("ipc_activation_demo")
        set_kind("binary")
        set_default(false)
        add_deps("ipc", "platform_backend", "common")
        set_exceptions("cxx")
        add_files("activation-demo.cc")
        if is_plat("mingw") then
            add_ldflags("-municode", {force = true})
        end
    target_end()
end
