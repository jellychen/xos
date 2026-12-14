target("cache_disk_tests")
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions("cxx")
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    add_deps("cache_disk")
    add_files("cache-tests.cc")
    add_tests("default")
target_end()
