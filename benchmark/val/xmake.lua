includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
local wasi = platform.system == "wasi"
local wasm = wasi or platform.system == "emscripten"
local runner = path.join(os.scriptdir(), "../mimalloc/run-wasi.mjs")
local generic_host = is_plat("cross") and platform.system == "generic" and
    get_config("arch") == os.arch() and table.contains(table.wrap(get_config("toolchain")), "clang")

local function val_test(name, scenario)
    target(name)
        set_kind("binary")
        set_default(false)
        set_exceptions(wasi and "no-cxx" or "cxx")
        if scenario == "unsupported" then
            -- Exercise the unavailable ABI path independently of the installed library.
            add_includedirs("../..")
            add_defines("XOS_VAL_DISABLE_CODEC")
            add_files("unsupported-tests.cc", "../../components/val/*.cc")
        else
            add_deps("val")
            if scenario == "value" then
                add_files("value-tests.cc", "value-stress.cc", "codec-tests.cc")
                if platform.pthread or platform.system == "cygwin" then
                    add_syslinks("pthread")
                end
            else
                add_files("value-bench.cc")
            end
        end
        if not is_cross() or generic_host or wasm then
            add_tests(scenario, {timeout = 30, group = scenario == "performance" and "benchmark" or nil})
        end
        if wasm then
            set_extension(wasi and ".wasm" or ".js")
            if not wasi then
                add_ldflags("-sENVIRONMENT=node", "-sALLOW_MEMORY_GROWTH=1", "-fexceptions",
                    {force = true})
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
end

val_test("val_tests", "value")
val_test("val_unsupported_tests", "unsupported")
val_test("val_bench", "performance")
