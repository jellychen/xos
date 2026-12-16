if is_plat("macosx", "windows", "mingw", "linux", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly") then
    target("sme_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_deps("sme")
        add_files("sme-tests.cc", "child.cc")
        add_tests("sme", {timeout = 90})
    target_end()

    target("sme_bench")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_deps("sme")
        add_files("sme-bench.cc", "child.cc")
    target_end()
end
