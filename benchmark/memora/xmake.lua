target("memora_tests")
    set_kind("binary")
    set_default(false)
    add_deps("memora")
    add_files("heap-tests.cc")
    if not is_plat("wasm", "wasi", "emscripten") then
        set_exceptions("cxx")
        add_tests("memora", {timeout = 60})
    end
target_end()

target("memora_bench")
    set_kind("binary")
    set_default(false)
    add_deps("memora")
    add_files("throughput.cc")
target_end()

if not XOS_MEMORA_SINGLE_THREAD then
    target("memora_cpu")
        set_kind("binary")
        set_default(false)
        add_deps("memora")
        add_files("cpu.cc")
    target_end()

    target("memora_mark")
        set_kind("binary")
        set_default(false)
        add_deps("memora")
        add_files("mark.cc")
    target_end()

    target("memora_alloc")
        set_kind("binary")
        set_default(false)
        add_deps("memora")
        add_files("allocation.cc")
    target_end()

    target("memora_publication_floor")
        set_kind("binary")
        set_default(false)
        add_deps("memora")
        add_files("publication-floor.cc")
    target_end()
end
