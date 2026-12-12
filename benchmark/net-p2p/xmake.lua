local profile = XOS_NET_P2P_TARGET
local wasi = profile.system == "wasi"
local wasm = wasi or profile.system == "emscripten"
local generic_host = profile.system == "generic" and is_plat("cross") and
    get_config("arch") == os.arch() and table.contains(table.wrap(get_config("toolchain")), "clang")

target("net_p2p_platform_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("net_p2p")
    add_files("platform-tests.cc")
    if not profile.available then
        add_defines("XOS_NET_P2P_EXPECT_UNSUPPORTED")
    end
    if not is_cross() or generic_host or wasm then
        add_tests("platform", {run_timeout = 10000})
    end
    if wasm then
        local runner = path.join(os.scriptdir(), "../mimalloc/run-wasi.mjs")
        set_extension(wasi and ".wasm" or ".js")
        if not wasi then
            add_ldflags("-sENVIRONMENT=node", {force = true})
        end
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

if profile.available then
    target("net_p2p_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("net_p2p")
        add_files("direct-tests.cc")
        if profile.desktop and not is_cross() then
            add_tests("direct", {run_timeout = 30000})
        end
    target_end()
    target("net_p2p_wait_benchmark")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("net_p2p")
        add_files("wait-benchmark.cc")
    target_end()
end
