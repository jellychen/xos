if is_plat("macosx", "windows", "mingw", "linux", "bsd", "solaris") then
    target("hooker_stream_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_defines("NXR_HOOKER_NATIVE")
        add_includedirs("../..")
        add_files("stream-tests.cc", "../../components/hooker/hooker.cc",
            "../../components/hooker/backend/session.cc", "../../components/hooker/backend/keys.cc")
        if is_plat("linux", "bsd", "solaris") then
            add_syslinks("pthread")
        end
        add_tests("stream", {timeout = 10})
    target_end()

    target("hooker_probe")
        set_kind("binary")
        set_default(false)
        add_deps("hooker")
        add_files("probe.cc")
        add_tests("startup", {runargs = {"--check"}, timeout = 15})
    target_end()
end
