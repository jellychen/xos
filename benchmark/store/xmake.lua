if not XOS_STORE_KV_BUILD.native then
    includes("support.lua")
    xos_store_support_test(XOS_STORE_KV_BUILD, "local_store", "store", os.scriptdir())
    return
end

local desktop_posix = is_plat("macosx", "linux", "bsd")
local desktop = desktop_posix or is_plat("windows", "mingw")

target("local_store_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("store")
    add_files("tests/kv-tests.cc")
    if desktop_posix then
        add_defines("XOS_STORE_TEST_DESKTOP_POSIX")
    end
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    if desktop then
        add_tests("local_store", {timeout = 30})
    end
target_end()
