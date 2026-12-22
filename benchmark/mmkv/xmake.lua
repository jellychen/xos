target("mmkv_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    add_deps("mmkv")
    if not XOS_MMKV_NATIVE then
        add_files("unsupported.cc")
        if is_plat("windows", "macosx", "linux", "bsd") then
            add_tests("unsupported")
        end
    else
        set_exceptions("cxx")
        add_files("mmkv-tests.cc")
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
        if is_plat("windows", "macosx", "linux", "bsd") then
            add_tests("settings", {timeout = 60})
            on_test(function (target)
                -- Each phase receives a fresh process but shares the same temporary profile.
                local root = path.absolute(os.tmpfile())
                local program = path.absolute(target:targetfile())
                local envs = {HOME = root, CFFIXED_USER_HOME = root, XDG_DATA_HOME = root}
                os.mkdir(root)
                local passed = true
                for _, phase in ipairs({"write", "read", "removed", "concurrent", "automatic"}) do
                    if os.execv(program, {phase, root}, {envs = envs, timeout = 15000}) ~= 0 then
                        print("MMKV test phase failed: " .. phase)
                        passed = false
                        break
                    end
                end
                if passed and target:is_plat("windows") then
                    import("core.base.process")
                    local reader = process.openv(program, {"reader", root})
                    local writer_status = os.execv(program, {"writer", root}, {timeout = 15000})
                    local done, reader_status = reader:wait(15000)
                    if done == 0 then
                        reader:kill()
                        reader:wait()
                    end
                    reader:close()
                    passed = done == 1 and reader_status == 0 and writer_status == 0
                    if not passed then
                        print("MMKV cross-process exchange failed")
                    end
                end
                os.tryrm(root)
                return passed
            end)
        end
    end
target_end()
