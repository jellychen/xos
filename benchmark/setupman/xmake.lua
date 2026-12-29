if is_plat("windows", "macosx", "linux") and not is_cross() then
    target("setupman-tests")
        set_kind("phony")
        set_default(false)
        add_deps("setupman")
        add_tests("packages")
        on_test(function (target)
            import("lib.detect.find_tool")
            local python = find_tool("python3") or find_tool("python")
            assert(python, "Python 3 is required to inspect SetupMan packages")
            os.vrunv(python.program, {path.join(target:scriptdir(), "packages.py"),
                path.absolute(target:dep("setupman"):targetfile())})
            return true
        end)
    target_end()
end
