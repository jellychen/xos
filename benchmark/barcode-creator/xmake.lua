local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))
local wasm = wasi or is_plat("wasm", "emscripten") or get_config("target_os") == "emscripten"
local generic_host = is_plat("cross") and get_config("target_os") == "generic" and
    get_config("arch") == os.arch() and table.contains(table.wrap(get_config("toolchain")), "clang")
local runner = path.join(os.scriptdir(), "../mimalloc/run-wasi.mjs")

local function creator_test(name, scenario)
    target(name)
        set_kind("binary")
        set_default(false)
        if scenario == "generate" then
            add_deps("barcode-creator", "barcode")
            add_files("barcode-creator-tests.cc", {cxflags = is_plat("windows") and "/utf-8" or nil})
        else
            add_files("support-tests.cc")
            if scenario == "unsupported" then
                -- Build a separate fallback so the production library retains its normal settings.
                add_defines("XOS_BARCODE_CREATOR_DISABLE_QR")
                add_includedirs("../..")
                add_files("../../components/barcode-creator/*.cc")
            else
                add_deps("barcode-creator")
            end
        end
        if wasm or not is_cross() or generic_host then
            add_tests(scenario, {timeout = 30})
        end
        if wasm then
            set_extension(wasi and ".wasm" or ".js")
            if wasi then
                set_exceptions("no-cxx")
            else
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
end

creator_test("barcode_creator_support_tests", "support")
creator_test("barcode_creator_unsupported_tests", "unsupported")
if XOS_COMPONENTS.barcode and get_config("barcode") ~= false then
    creator_test("barcode_creator_tests", "generate")
end
