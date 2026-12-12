local platform = xos_sensors_platform(get_config("plat") or os.host(),
    get_config("target_os"), get_config("toolchain"), xos_common_platform)

target("sensors-tests")
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions(platform == "wasi" and "no-cxx" or "cxx")
    add_deps("sensors")
    local unsupported = {"tvos", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly",
                         "solaris", "aix", "haiku", "cygwin", "wasi", "generic"}
    if has_config("sensors_portable") or table.contains(unsupported, platform) then
        add_defines("XOS_SENSORS_EXPECT_UNSUPPORTED")
    end
    add_files("sensors-tests.cc", "test-backend.cc")
    set_default(false)
    add_tests("sensors")
target_end()
