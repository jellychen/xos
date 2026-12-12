includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
local wasi = platform.system == "wasi"
local wasm = wasi or platform.system == "emscripten"
local runner = path.join(os.scriptdir(), "run-wasi.mjs")
local generic_host = is_plat("cross") and platform.system == "generic" and
    get_config("arch") == os.arch() and table.contains(table.wrap(get_config("toolchain")), "clang")

target("toml_tests")
    set_kind("binary")
    set_default(false)
    add_deps("toml")
    add_files("portable-tests.cc")
    if not has_config("toml_file_io") then
        add_defines("XOS_TOML_TEST_MEMORY_ONLY")
    end
    if not wasi and platform.system ~= "generic" then
        set_exceptions("cxx")
    end
    if not wasm and platform.system ~= "generic" and has_config("toml_file_io") then
        add_defines("XOS_TOML_TEST_FILES")
        add_files("toml-tests.cc")
    end
    if not is_cross() or generic_host or wasm then
        add_tests("toml")
    end
    if wasm then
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
