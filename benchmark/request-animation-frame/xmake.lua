target("raf-tests")
    set_kind("binary")
    add_files("queue.cc", "../../components/request-animation-frame/animation.cc",
        "../../components/request-animation-frame/request-animation-frame.cc")
    add_tests("queue")
target_end()

if is_plat("macosx") then
    target("raf-macos-tests")
        set_kind("binary")
        add_deps("request-animation-frame")
        add_files("macos.mm", {mxxflags = "-fobjc-arc"})
        add_tests("native")
    target_end()
end

target("raf-unsupported-tests")
    set_kind("binary")
    add_files("unsupported.cc", "../../components/request-animation-frame/request-animation-frame.cc",
        "../../components/request-animation-frame/platform/generic/backend.cc")
    add_tests("unsupported")
target_end()

if is_plat("windows", "mingw") then
    target("raf-windows-tests")
        set_kind("binary")
        add_deps("request-animation-frame")
        add_files("windows.cc")
        add_tests("native")
    target_end()
end
