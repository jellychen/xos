local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))
local emscripten = is_plat("wasm") and not wasi
local native = is_plat("macosx", "linux", "windows", "bsd")
local override_mode = get_config("mimalloc_override") or "auto"

target("mimalloc_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("mimalloc")
    add_files("allocator-tests.cc")
    if emscripten or wasi then
        set_extension(wasi and ".wasm" or ".js")
        if emscripten then
            add_ldflags("-sENVIRONMENT=node", "-fexceptions", {force = true})
        end
        local runner = path.join(os.scriptdir(), "run-wasi.mjs")
        add_tests("mimalloc-api-and-stl")
        on_test(function (target)
            import("lib.detect.find_tool")
            local node = assert(find_tool("node"), "Node.js is required to run the WebAssembly tests")
            local args = {path.absolute(target:targetfile())}
            if wasi then
                table.insert(args, 1, runner)
            end
            os.vrunv(node.program, args)
            return true
        end)
    elseif native then
        add_tests("mimalloc-api-and-stl")
    end
target_end()

if not native or override_mode == "off" then
    return
end

target("mimalloc_link_tests")
    set_kind("binary")
    set_default(false)
    add_deps("mimalloc")
    add_files("link-tests.cc")
    add_tests("mimalloc-link-only")
target_end()

for _, allocator in ipairs({"system", "mimalloc"}) do
    target("mimalloc_bench_" .. allocator)
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_files("allocation-bench.cc")
        if is_plat("linux", "bsd") then
            add_syslinks("pthread")
        end
        if allocator == "mimalloc" then
            add_deps("mimalloc")
        end
    target_end()
end
