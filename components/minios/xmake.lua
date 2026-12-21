local directory = os.scriptdir()
if os.projectdir() == directory then
    set_project("minios")
end

includes("xmake.config.lua")

task("minios")
    set_category("build")
    on_run(function ()
        import("core.base.option")

        local arch = option.get("arch")
        local adaptive = option.get("adaptive")
        local memory = option.get("memory")
        assert(not adaptive or arch == "armv6", "The adaptive compact build targets ARMv6")
        assert(not memory or arch ~= "all", "Select an architecture for a RAM override")
        local system = option.get("system")
        local desktop = option.get("desktop")
        local uefi = option.get("uefi")
        local arguments = {"-C", directory}
        local config = option.get("modules")
        if config then
            table.insert(arguments, "MODULE_CONFIG=" .. path.absolute(config))
        end
        if arch ~= "all" then
            table.insert(arguments, "ARCH=" .. arch)
        end
        if adaptive then
            table.insert(arguments, "RAM_PROFILE=adaptive")
        end
        if memory then
            assert(memory:match("^%d+[kKmMgGtT]$"), "Specify a RAM size such as 192K or 8M")
            table.insert(arguments, "MEMORY=" .. memory)
        end
        if option.get("list-groups") then
            table.insert(arguments, "-s")
            table.insert(arguments, "list-module-groups")
        elseif arch == "all" then
            assert(not option.get("run") and not system and not desktop and not uefi, "Select one architecture when running MiniOS")
            table.insert(arguments, "matrix")
        else
            assert(not system or arch == "arm64", "The filesystem and NIC target currently uses arm64")
            assert(not desktop or arch == "arm64", "The graphical desktop currently uses arm64")
            assert(not desktop or not system, "Choose either desktop or the network system target")
            assert(not uefi or arch == "arm64", "UEFI boot currently uses arm64")
            local action
            if uefi then
                action = desktop and "run-uefi-desktop" or (system and "run-uefi-system" or "run-uefi")
            else
                action = desktop and "run-desktop" or
                    (system and "run-system" or (option.get("run") and "run" or "all"))
            end
            table.insert(arguments, action)
        end
        os.execv("make", arguments)
    end)
    set_menu {
        usage = "xmake minios [options]",
        description = "Build or boot the freestanding MiniOS kernel.",
        options = {
            {"a", "arch", "kv", "arm64", "Build one architecture, or all for the build matrix."},
            {nil, "adaptive", "k", nil, "Share ARMv6 frames dynamically, starting at 192 KiB."},
            {nil, "memory", "kv", nil, "RAM supplied to the emulator, for example 192K or 8M."},
            {nil, "modules", "kv", nil, "Path to a MiniOS module configuration."},
            {nil, "list-groups", "k", nil, "Show effective module switches by group without building."},
            {"r", "run", "k", nil, "Boot the selected kernel in QEMU."},
            {"s", "system", "k", nil, "Boot ARM64 with a persistent disk and a VirtIO NIC."},
            {"g", "desktop", "k", nil, "Boot the ARM64 desktop with keyboard, tablet and a disk."},
            {"e", "uefi", "k", nil, "Boot Arm64 through the EFI System Partition."},
        }
    }
task_end()
