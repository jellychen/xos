if XOS_COMET_NATIVE_TARGET then
    local uv_root = get_config("comet_libuv_root")
    target("comet_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("comet")
        add_files("comet-tests.cc")
        if uv_root and uv_root ~= "" then
            add_sysincludedirs(path.join(uv_root, "include"))
        end
        add_tests("loopback", {timeout = 45})
    target_end()

    target("comet_capacity")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("comet")
        add_files("capacity.cc")
        if uv_root and uv_root ~= "" then
            add_sysincludedirs(path.join(uv_root, "include"))
        end
        add_tests("tcp-recovery", {runargs = {"tcp", "128", "1000", "2", "3"}, timeout = 30})
        add_tests("kcp-recovery", {runargs = {"kcp", "128", "1000", "2", "3"}, timeout = 30})
    target_end()
end
