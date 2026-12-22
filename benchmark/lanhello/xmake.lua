-- The library and its tests must agree even if an optional target SDK fails the link probe.
local build = XOS_LANHELLO_BUILD
local system = build.platform.system

target("lanhello_tests")
    set_kind("binary")
    set_default(false)
    add_deps("lanhello")
    add_cxxflags("/utf-8", {tools = "cl"})
    set_exceptions(build.portable and "no-cxx" or "cxx")
    if build.native then
        add_files("lanhello-tests.cc")
        if build.platform.windows then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
        end
    else
        add_files("unsupported-tests.cc")
        if system == "emscripten" then
            set_filename("lanhello_tests.js")
        elseif system == "wasi" then
            set_filename("lanhello_tests.wasm")
        end
    end
    if not is_plat("cross") and (build.platform.windows or build.platform.launch) and
        system ~= "android" and system ~= "harmony" then
        add_tests("lanhello", {timeout = 10})
    end
target_end()

if build.native and is_plat("macosx", "linux", "windows", "mingw") then
    target("lanhello_runtime_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("lanhello")
        if build.platform.windows then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
            add_files("windows-runtime-tests.cc")
        else
            add_files("runtime-tests.cc")
        end
        add_tests("runtime", {timeout = 10})
    target_end()
end
