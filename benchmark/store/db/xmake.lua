if is_plat("macosx", "linux", "bsd", "windows", "mingw", "android", "harmony",
           "iphoneos", "appletvos", "watchos", "applexros") then
    target("store_db_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("store_db")
        add_files("db-tests.cc", "orm-tests.cc")
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
        if is_plat("macosx", "linux", "bsd", "windows", "mingw") then
            add_tests("store_db", {timeout = 30000})
        end
    target_end()

    target("store_db_example")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("store_db")
        add_files("db-example.cc")
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
    target_end()
end

if is_plat("macosx", "linux", "bsd", "windows", "mingw") then
    target("store_db_bench")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("store_db")
        add_files("db-bench.cc")
    target_end()

    target("store_db_workload_bench")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("store_db")
        add_files("db-workload-bench.cc")
    target_end()
end
