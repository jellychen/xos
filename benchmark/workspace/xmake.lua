if not XOS_COMMON_PLATFORM.portable or XOS_COMMON_PLATFORM.system == "emscripten" then
    target("workspace-tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_deps("workspace")
        add_cxxflags("/utf-8", {tools = "cl"})
        add_files("workspace-tests.cc")
        add_tests("filesystem")
    target_end()

    target("workspace-regressions")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_deps("workspace")
        add_files("regression-tests.cc")
        for _, name in ipairs({"replacement", "callback", "invalid-open", "lines", "text-search", "pagination"}) do
            add_tests(name, {runargs = {name}})
        end
    target_end()
end

if not XOS_COMMON_PLATFORM.portable then
    target("workspace-concurrency")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_deps("workspace")
        add_files("concurrency-tests.cc")
        add_tests("shared-instance")
    target_end()
end
