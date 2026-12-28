if is_plat("macosx", "windows", "mingw", "linux", "bsd") then
    target("file-selector-tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_deps("file-selector")
        add_cxxflags("/utf-8", {tools = "cl"})
        add_files("file-selector-tests.cc")
        if get_config("file_selector_backend") == "generic" then
            add_defines("XOS_TEST_GENERIC_SELECTOR")
        end
        add_tests("selection")
    target_end()
end

if is_plat("macosx", "linux", "bsd") and not is_cross() then
    target("file-selector-portal-tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_files("portal-tests.cc", "../../components/file-selector/file-selector.cc",
            "../../components/file-selector/platform/portal/*.cc", "../../common/strings/utf8.cc")
        add_tests("session", {timeout = 30})
        on_test(function (target)
            os.vrunv("python3", {path.join(target:scriptdir(), "portal-session.py"),
                path.absolute(target:targetfile())})
            return true
        end)
    target_end()
end
