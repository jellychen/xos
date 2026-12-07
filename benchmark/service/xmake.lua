if not is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "netbsd",
               "openbsd", "dragonfly", "haiku", "solaris", "aix", "cygwin", "msys") then
    return
end

target("service_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("service")
    add_files("service-tests.cc")
    add_tests("wire", {group = "service-release", timeout = 35})
    on_test(function (target)
        local python = is_host("windows") and "python" or "python3"
        local tls = has_config("service_tls") and "tls" or "plain"
        return os.execv(python, {path.join(target:scriptdir(), "service-tests.py"),
                                 path.absolute(target:targetfile()), tls}) == 0
    end)
target_end()
