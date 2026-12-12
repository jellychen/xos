local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))

-- A known Wayland session exercises the same contract on builds with an X11 backend.
if has_config("hooker_stub") or (not platform.windows and platform.system ~= "macos" and
    not has_config("nxr_hooker_cygwin_win32")) then
    target("hooker_unsupported_tests")
        set_kind("binary")
        set_default(false)
        add_deps("hooker")
        add_files("unsupported-tests.cc")
        set_runenv("XDG_SESSION_TYPE", "wayland")
        add_tests("unsupported", {timeout = 10})
    target_end()
end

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
