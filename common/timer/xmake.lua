if not xos_common_platform then
    includes("../platform.lua")
end
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))

target("timer")
    set_kind("static")
    set_basename("xos_timer")
    add_includedirs("../..", {public = true})
    if platform.portable then
        xos_common_portable_runtime(platform.system)
    else
        set_exceptions("cxx")
    end
    add_headerfiles("../types/(system-support.h)", {prefixdir = "common/types"})
    add_headerfiles("(timer.h)", "(timer-handle.h)", "(timer-callback.h)", {prefixdir = "common/timer"})
    add_files("timer.cc", "timer-heap.cc", "timer-wheel.cc")
    if platform.pthread then
        add_syslinks("pthread", {public = true})
    end
target_end()
