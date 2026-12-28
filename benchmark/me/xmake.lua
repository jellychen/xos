target("me-tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    add_deps("me")
    add_files("me-tests.cc")
    if XOS_ME_PLATFORM == "generic" then
        add_defines("XOS_ME_TEST_GENERIC")
    end
    add_tests("process", {runargs = {"two words", "last"}})
target_end()

if is_plat("macosx", "linux", "windows", "mingw") then
    target("me-generic-tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_includedirs("../..")
        add_defines("XOS_ME_TEST_GENERIC")
        add_files("me-tests.cc", "../../components/me/me.cc",
            "../../components/me/platform/portable/*.cc", "../../components/me/platform/generic/*.cc")
        add_tests("portable")
    target_end()
end
