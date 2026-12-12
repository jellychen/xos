local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))
local wasm = wasi or is_plat("wasm", "emscripten") or get_config("target_os") == "emscripten"
local generic_host = is_plat("cross") and get_config("target_os") == "generic" and
    get_config("arch") == os.arch() and table.contains(table.wrap(get_config("toolchain")), "clang")
local runner = path.join(os.scriptdir(), "run-wasi.mjs")

local function barcode_test(name, scenario, override)
    target(name)
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_files("barcode-tests.cc")
        if override then
            -- Exercise the alternate library build without changing the production target.
            add_defines(override)
            add_includedirs("../..")
            add_files("../../components/barcode/*.cc")
        else
            add_deps("barcode")
        end
        if wasm or not is_cross() or generic_host then
            add_tests(scenario, {timeout = 30})
        end
        if wasm then
            set_extension(wasi and ".wasm" or ".js")
            if wasi then
                set_exceptions("no-cxx")
            else
                add_ldflags("-sENVIRONMENT=node", "-sALLOW_MEMORY_GROWTH=1", {force = true})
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

barcode_test("barcode_tests", "scan")
barcode_test("barcode_scalar_tests", "scalar", "XOS_BARCODE_DISABLE_SIMD")
barcode_test("barcode_unsupported_tests", "unsupported", "XOS_BARCODE_DISABLE_QR")
