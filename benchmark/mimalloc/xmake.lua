local platform = XOS_MIMALLOC_PLATFORM
local wasi = platform.system == "WASI"
local native = is_plat("macosx", "linux", "bsd", "windows", "haiku", "solaris", "cygwin", "msys")

local function allocation_test(target_name, test_name, source)
    target(target_name)
        set_kind("binary")
        set_default(false)
        set_exceptions(wasi and "no-cxx" or "cxx")
        add_deps("mimalloc")
        add_files(source)
        if platform.wasm or native then
            add_tests(test_name)
        end
        if platform.wasm then
            set_extension(wasi and ".wasm" or ".js")
            if not wasi then
                add_ldflags("-sENVIRONMENT=node", "-fexceptions", {force = true})
            end
            local runner = path.join(os.scriptdir(), "run-wasi.mjs")
            on_test(function (target)
                import("lib.detect.find_tool")
                local node = assert(find_tool("node"), "Node.js is required to run WebAssembly tests")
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

allocation_test("mimalloc_tests", "mimalloc-api-and-stl", "allocator-tests.cc")
if platform.override then
    allocation_test("mimalloc_link_tests", "mimalloc-link-only", "link-tests.cc")
end

if not native or not platform.override then
    return
end

for _, allocator in ipairs({"system", "mimalloc"}) do
    target("mimalloc_bench_" .. allocator)
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_files("allocation-bench.cc")
        if platform.elf then
            add_syslinks("pthread")
        end
        if allocator == "mimalloc" then
            add_deps("mimalloc")
        end
    target_end()
end
