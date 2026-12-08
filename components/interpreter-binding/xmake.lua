target("interpreter_binding")
    set_kind("static")
    set_exceptions("cxx")
    add_deps("interpreter", {public = true})
    add_headerfiles("(interpreter-binding.h)", "(console/console.h)", "(performance/performance.h)",
                    {prefixdir = "components/interpreter-binding"})
    add_files("interpreter-binding.cc", "console/console.cc", "performance/performance.cc")

    if is_plat("windows") then
        add_cxxflags("/Zc:__cplusplus")
    end

    on_config(function (target)
        local engine = target:dep("interpreter")
        for _, include in ipairs(engine:get("sysincludedirs") or {}) do
            target:add("sysincludedirs", include)
        end
        for _, define in ipairs(engine:get("defines") or {}) do
            target:add("defines", define)
        end
    end)
target_end()
