if is_plat("macosx", "windows", "mingw", "linux", "bsd") then
    target("usb_enum_bench")
        set_kind("binary")
        set_default(false)
        add_deps("usb")
        add_files("enum-benchmark.cc")
    target_end()

    target("usb_inventory_tests")
        set_kind("binary")
        set_default(false)
        add_deps("usb")
        add_files("inventory-tests.cc")
        add_tests("inventory", {timeout = 20})
    target_end()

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

local target_os = (get_config("target_os") or ""):lower():gsub("[%s_/%-]", "")
if is_plat("wasm") and target_os ~= "wasi" and
    not table.contains(table.wrap(get_config("toolchain")), "wasi") and
    get_config("usb_backend") ~= "none" then
    target("usb_webusb_tests")
        set_kind("binary")
        set_extension(".js")
        set_default(false)
        add_deps("usb")
        add_files("usb-tests.cc")
        add_ldflags("-sENVIRONMENT=node", "--pre-js",
            path.join(os.scriptdir(), "webusb-fixture.js"), {force = true})
        add_tests("webusb", {timeout = 30})
        on_test(function (target)
            return os.execv("node", {path.absolute(target:targetfile())}) == 0
        end)
    target_end()
end
