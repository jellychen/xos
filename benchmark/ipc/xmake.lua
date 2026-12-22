local desktop = is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "netbsd",
    "openbsd", "dragonfly")

if desktop and not has_config("ipc_demo_only") then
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
        if is_plat("mingw") then
            add_ldflags("-municode", {force = true})
        end
        add_tests("ipc", {timeout = 30})
    target_end()
end

if desktop or is_plat("solaris", "illumos") then
    target("ipc_activation_demo")
        set_kind("binary")
        set_default(false)
        add_deps("ipc")
        set_exceptions("cxx")
        add_files("activation-demo.cc", "../../common/json/parser.cc", "../../common/json/writer.cc",
            "../../common/types/value.cc", "../../common/strings/utf8.cc")
        if is_plat("mingw") then
            add_ldflags("-municode", {force = true})
        end
    target_end()
end
