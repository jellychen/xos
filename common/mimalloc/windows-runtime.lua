rule("xos.common.mimalloc.windows-runtime")
    after_load(function (target)
        if not (target:is_binary() or target:is_shared()) or not target:dep("mimalloc") then
            return
        end

        -- The upstream redirect replaces the dynamic CRT heap at process startup.
        if not target:get("runtimes") then
            target:set("runtimes", is_mode("debug") and "MDd" or "MD")
        end
        assert(target:has_runtime("MD", "MDd"),
               target:name() .. " must use the dynamic CRT (/MD or /MDd) with mimalloc")
        for _, dependency in ipairs(target:orderdeps()) do
            assert(not dependency:has_runtime("MT", "MTd"),
                   dependency:name() .. " uses a static CRT in the mimalloc link graph")
        end
    end)

    after_build(function (target)
        local allocator = target:dep("mimalloc")
        if not allocator or not (target:is_binary() or target:is_shared()) then
            return
        end

        -- Make a directly launched executable work without xmake's package PATH.
        local upstream = allocator:pkg("xos_mimalloc_upstream")
        local bindir = path.join(upstream:get("installdir"), "bin")
        local dlls = os.files(path.join(bindir, "mimalloc*.dll"))
        assert(#dlls == 2, "mimalloc.dll and the architecture-specific redirect DLL are required")
        for _, dll in ipairs(dlls) do
            os.cp(dll, target:targetdir(), {copy_if_different = true})
        end
    end)
rule_end()
