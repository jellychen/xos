includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
local wasi = platform.system == "wasi"
local wasm = wasi or platform.system == "emscripten"
local runner = path.join(os.scriptdir(), "../mimalloc/run-wasi.mjs")

local function blob_test(name)
    set_kind("binary")
    set_default(false)
    if wasm then
        set_extension(wasi and ".wasm" or ".js")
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
    add_tests(name)
end

target("include_blob_tests")
    blob_test("include-blob")
    add_rules("include-blob", {files = "empty.bin"})
    add_files("include-blob-tests.cc", "other-translation-unit.cc")
    add_files("all-bytes.bin", {rule = "include-blob", blob = "AllBytes", blob_alignment = 128})
    add_files("hello blob.txt", {rule = "include-blob", blob_portable = true})
target_end()

target("include_blob_unsupported_tests")
    blob_test("include-blob-unsupported")
    add_defines("XOS_INCLUDE_BLOB_DISABLED")
    add_rules("include-blob", {files = "all-bytes.bin"})
    add_files("unsupported-tests.cc")
    add_files("empty.bin", {rule = "include-blob", blob_portable = true})
target_end()
