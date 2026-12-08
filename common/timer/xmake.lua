includes("../abseil-package.lua")

target("timer")
    set_kind("static")
    set_basename("xos_timer")
    set_exceptions("cxx")
    add_includedirs("../..", {public = true})
    add_packages("xos_abseil", {public = true})
    add_headerfiles("(timer.h)", "(timer-handle.h)", {prefixdir = "common/timer"})
    add_files("timer.cc", "timer-heap.cc", "timer-wheel.cc")
    if is_plat("linux") then
        add_syslinks("pthread", {public = true})
    end
target_end()
