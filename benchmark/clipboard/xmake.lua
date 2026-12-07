if is_plat("macosx", "windows", "mingw", "linux", "bsd", "freebsd", "netbsd", "openbsd") then
    target("clipboard_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("clipboard")
        add_files("clipboard-tests.cc")
        if is_plat("linux", "bsd", "freebsd", "netbsd", "openbsd") then
            add_syslinks("pthread")
        end
        add_tests("clipboard", {timeout = 20})
    target_end()
end

if is_plat("macosx") and get_config("clipboard_backend") ~= "none" then
    target("clipboard_apple_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("clipboard")
        add_files("apple-tests.mm", {mxxflags = "-fobjc-arc"})
        add_defines("XOS_CLIPBOARD_NATIVE_DISPATCH")
        add_tests("pasteboard")
    target_end()
end

if is_plat("windows", "mingw") and get_config("clipboard_backend") ~= "none" then
    target("clipboard_windows_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("clipboard")
        add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
        add_files("windows-tests.cc")
        add_tests("formats", {timeout = 20})
    target_end()
end
