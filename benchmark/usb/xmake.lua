if is_plat("macosx", "windows", "mingw", "linux", "bsd") then
    target("usb_tests")
        set_kind("binary")
        set_default(false)
        add_deps("usb")
        add_files("usb-tests.cc")
        add_tests("usb", {timeout = 20})
    target_end()
end

target("usb_list")
    set_kind("binary")
    set_default(false)
    add_deps("usb")
    add_files("list.cc")
target_end()
