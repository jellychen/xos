local build = XOS_COMET_BUILD
if build.native then
    local uv_root = get_config("comet_libuv_root")
    target("comet_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("comet")
        add_files("comet-tests.cc")
        if build.system == "windows" then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
        end
        if uv_root and uv_root ~= "" then
            add_sysincludedirs(path.join(uv_root, "include"))
        end
        add_tests("loopback", {timeout = 45})
    target_end()

    target("comet_capacity")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("comet")
        add_files("capacity.cc")
        if build.system == "windows" then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
        end
        if uv_root and uv_root ~= "" then
            add_sysincludedirs(path.join(uv_root, "include"))
        end
        add_tests("tcp-recovery", {runargs = {"tcp", "128", "1000", "2", "3"}, timeout = 30})
        add_tests("kcp-recovery", {runargs = {"kcp", "128", "1000", "2", "3"}, timeout = 30})
    target_end()
else
    target("comet_unsupported_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("no-cxx")
        add_deps("comet")
        add_files("unsupported-tests.cc")
        add_tests("unsupported")
        local wasi = build.system == "wasi"
        if wasi or build.system == "emscripten" then
            set_extension(wasi and ".wasm" or ".js")
            if not wasi then
                add_ldflags("-sENVIRONMENT=node", {force = true})
            end
            local runner = path.join(os.scriptdir(), "../mimalloc/run-wasi.mjs")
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
