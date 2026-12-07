task("minios")
    set_category("build")
    on_run(function ()
        import("core.base.option")

        local arch = option.get("arch")
        local system = option.get("system")
        local directory = path.join(os.projectdir(), "components", "minios")
        if arch == "all" then
            assert(not option.get("run") and not system, "Select one architecture when running MiniOS")
            os.execv("make", {"-C", directory, "matrix"})
        else
            assert(not system or arch == "arm64", "The filesystem and NIC target currently uses arm64")
            local action = system and "run-system" or (option.get("run") and "run" or "all")
            os.execv("make", {"-C", directory, action, "ARCH=" .. arch})
        end
    end)
    set_menu {
        usage = "xmake minios [options]",
        description = "Build or boot the freestanding MiniOS kernel.",
        options = {
            {"a", "arch", "kv", "arm64", "Build one architecture, or all for the build matrix."},
            {"r", "run", "k", nil, "Boot the selected kernel in QEMU."},
            {"s", "system", "k", nil, "Boot ARM64 with a persistent disk and a VirtIO NIC."},
        }
    }
task_end()
