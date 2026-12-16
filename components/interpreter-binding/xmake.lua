if os.projectdir() == os.scriptdir() then
    set_project("interpreter-binding")
end

target("interpreter-binding")
    set_kind("static")
    add_deps("interpreter", {public = true})
    add_headerfiles("(system-support.h)", "(interpreter-binding.h)",
                    "(console/console.h)", "(performance/performance.h)",
                    {prefixdir = "components/interpreter-binding"})
    add_files("system-support.cc")
    if not XOS_INTERPRETER_TARGET.native then
        if XOS_INTERPRETER_TARGET.system == "wasi" then
            set_exceptions("no-cxx")
        end
        add_files("unsupported.cc")
        target_end()
        return
    end

    set_exceptions("cxx")
    add_files("interpreter-binding.cc", "console/console.cc", "performance/performance.cc")

    if is_plat("windows") then
        add_cxxflags("/Zc:__cplusplus")
    end
target_end()
