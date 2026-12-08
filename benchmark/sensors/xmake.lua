local wasi = is_plat("wasi") or get_config("target_os") == "wasi" or
    table.contains(table.wrap(get_config("toolchain")), "wasi")

target("sensors-tests")
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("sensors")
    add_files("sensors-tests.cc", "test-backend.cc")
    set_default(false)
    add_tests("sensors")
target_end()
