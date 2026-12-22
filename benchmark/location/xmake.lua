if is_plat("macosx", "windows", "mingw", "linux", "bsd", "freebsd", "netbsd", "openbsd",
           "dragonfly", "solaris", "aix", "haiku", "cygwin", "msys") then
    target("location_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("location")
        add_files("location-tests.cc")
        if is_plat("windows", "mingw") then
            add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "XOS_TEST_WINDOWS_LOCATION")
        end
        add_tests("location", {timeout = 20})
    target_end()

    -- Exercise the actual portable backend even when the host has a native service.
    target("location_unsupported_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_includedirs("../..")
        add_files("unsupported-tests.cc", "../../components/location/*.cc",
                  "../../components/location/backend/backend.cc",
                  "../../components/location/backend/generic/position.cc")
        if is_plat("linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "solaris", "aix") then
            add_syslinks("pthread")
        end
        add_tests("unsupported", {timeout = 10})
    target_end()
end
