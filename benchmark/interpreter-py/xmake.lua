target("interpreter_py_tests")
    set_kind("binary")
    set_default(false)
    add_deps("interpreter-py")
    add_files("*-tests.cc")
    local fixture = path.join(os.scriptdir(), "fixture.py"):gsub("\\", "/")
    add_defines('XOS_PYTHON_TEST_FILE="' .. fixture .. '"')
    add_tests("bindings", {timeout = 30})
target_end()

target("interpreter_py_bench")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    if is_mode("release") then
        set_policy("build.optimization.lto", true)
    end
    add_deps("interpreter-py")
    add_files("interpreter-bench.cc", "baseline.cc")
    after_load(function (target)
        -- Only the handwritten baseline needs access to the CPython headers.
        local library = target:dep("interpreter-py")
        target:add("sysincludedirs", library:get("sysincludedirs"))
        if library:is_shared() then
            for _, field in ipairs({"linkdirs", "links", "rpathdirs"}) do
                if library:get(field) then
                    target:add(field, library:get(field))
                end
            end
        end
    end)
target_end()
