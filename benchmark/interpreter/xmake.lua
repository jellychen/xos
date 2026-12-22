local build = XOS_INTERPRETER_TARGET
local with_inspector = XOS_BUILD_INTERPRETER_INSPECTOR == true or
    (XOS_BUILD_INTERPRETER_INSPECTOR == nil and has_config("interpreter_inspector"))

target("interpreter_support_tests")
    set_kind("binary")
    set_default(false)
    add_deps("interpreter")
    add_files("support-tests.cc")
    if with_inspector then
        add_deps("inspector")
        add_defines("XOS_INTERPRETER_TEST_INSPECTOR")
    end
    if build.system == "emscripten" then
        set_filename("interpreter_support_tests.js")
    elseif build.system == "wasi" then
        set_filename("interpreter_support_tests.wasm")
    end
    if is_plat(os.host()) then
        add_tests("support", {timeout = 10})
    end
target_end()

if not XOS_COMPONENTS or XOS_COMPONENTS["interpreter-binding"] then
    target("interpreter_binding_tests")
        set_kind("binary")
        set_default(false)
        add_deps("interpreter-binding")
        if build.native then
            set_exceptions("cxx")
            add_files("binding-tests.cc")
        else
            add_files("binding-unsupported-tests.cc")
        end
        if build.system == "emscripten" or build.system == "wasi" then
            local wasi = build.system == "wasi"
            local runner = path.join(os.scriptdir(), "../mimalloc/run-wasi.mjs")
            set_extension(wasi and ".wasm" or ".js")
            if wasi then
                set_exceptions("no-cxx")
            else
                add_ldflags("-sENVIRONMENT=node", {force = true})
            end
            add_tests("extensions", {timeout = 30})
            on_test(function (target)
                import("lib.detect.find_tool")
                local node = assert(find_tool("node"), "Node.js is required for WebAssembly tests")
                local args = {path.absolute(target:targetfile())}
                if wasi then
                    table.insert(args, 1, runner)
                end
                os.vrunv(node.program, args)
                return true
            end)
        elseif is_plat(os.host()) then
            add_tests("extensions", {timeout = 30})
        end
    target_end()
end

if not build.native then
    return
end

target("interpreter_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    -- Preserve UTF-8 script literals and fixture paths on non-UTF-8 Windows locales.
    if is_plat("windows") then
        add_cxxflags("/utf-8", {tools = {"cl", "clang_cl"}})
    end
    add_deps("interpreter")
    add_files("interpreter-tests.cc", "conversion-tests.cc", "workflow-tests.cc", "host-api-tests.cc")
    add_tests("bindings", {timeout = 30})
target_end()

target("interpreter_bench")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("interpreter")
    add_files("interpreter-bench.cc")
target_end()

if with_inspector and build.inspector then
    local fixture = path.join(os.scriptdir(), "inspector", "test-devtools.py")
    target("interpreter_inspector_demo")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("inspector")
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
