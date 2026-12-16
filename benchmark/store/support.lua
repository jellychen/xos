-- Keep the dependency-free test runnable with a native compiler, Emscripten or WASI.
function xos_store_support_test(build, test_name, library, path_to_tests)
    local wasi = build.system == "wasi"
    target(test_name .. "_unsupported_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("no-cxx")
        add_deps(library)
        add_files(path.join(path_to_tests, "tests/unsupported.cc"))
        if library == "db" then
            add_defines("XOS_STORE_TEST_DB")
        end
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
        add_tests("unsupported")
        if wasi or build.system == "emscripten" then
            set_extension(wasi and ".wasm" or ".js")
            if not wasi then
                add_ldflags("-sENVIRONMENT=node", {force = true})
            end
            local runner = path.join(path_to_tests, "../mimalloc/run-wasi.mjs")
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
        end
    target_end()
end
