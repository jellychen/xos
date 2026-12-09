target("interpreter_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("interpreter")
    add_files("interpreter-tests.cc", "conversion-tests.cc", "workflow-tests.cc")
    add_tests("bindings", {timeout = 30})
target_end()

if not XOS_COMPONENTS or XOS_COMPONENTS["interpreter-binding"] then
    target("interpreter_binding_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("interpreter_binding")
        add_files("binding-tests.cc")
        add_tests("extensions", {timeout = 30})
    target_end()
end

target("interpreter_bench")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("interpreter")
    add_files("interpreter-bench.cc")
target_end()

if XOS_BUILD_INTERPRETER_INSPECTOR == true or
   (XOS_BUILD_INTERPRETER_INSPECTOR == nil and has_config("interpreter_inspector")) then
    local fixture = path.join(os.scriptdir(), "inspector", "test-devtools.py")
    target("interpreter_inspector_demo")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("interpreter_inspector")
        add_files("inspector/inspect-demo.cc")
        add_tests("devtools", {timeout = 35})
        on_test(function (target)
            import("lib.detect.find_tool")
            local python = find_tool("python3") or find_tool("python")
            assert(python, "Python 3 is required for the DevTools protocol smoke test.")
            os.vrunv(python.program, {fixture, path.absolute(target:targetfile())})
            return true
        end)
    target_end()
end
