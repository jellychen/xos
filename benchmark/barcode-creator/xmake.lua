if XOS_COMPONENTS.barcode and get_config("barcode") ~= false and
    is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "netbsd",
            "openbsd", "dragonfly", "aix", "solaris", "haiku", "cygwin", "msys") then
    target("barcode_creator_tests")
        set_kind("binary")
        set_default(false)
        add_deps("barcode-creator", "barcode")
        add_files("barcode-creator-tests.cc", {cxflags = is_plat("windows") and "/utf-8" or nil})
        add_tests("generate", {timeout = 30})
    target_end()
end
