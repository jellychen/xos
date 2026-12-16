if os.projectdir() == os.scriptdir() then
    set_project("minios")
end

includes("xmake.config.lua")

task("minios")
    set_category("build")
    on_run(function ()
        import("core.base.option")

        local arch = option.get("arch")
        local system = option.get("system")
        local desktop = option.get("desktop")
        local uefi = option.get("uefi")
        local directory = path.join(os.projectdir(), "components", "minios")
        local config = option.get("modules") or path.join(directory, "xmake.config.lua")
        local modules = "MODULE_CONFIG=" .. path.absolute(config)
        if option.get("list-groups") then
            os.execv("make", {"-s", "-C", directory, "list-module-groups", modules})
        elseif arch == "all" then
            assert(not option.get("run") and not system and not desktop and not uefi, "Select one architecture when running MiniOS")
            os.execv("make", {"-C", directory, "matrix", modules})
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
            os.execv("make", {"-C", directory, action, modules, "ARCH=" .. arch})
        end
    end)
    set_menu {
        usage = "xmake minios [options]",
        description = "Build or boot the freestanding MiniOS kernel.",
        options = {
            {"a", "arch", "kv", "arm64", "Build one architecture, or all for the build matrix."},
            {nil, "modules", "kv", nil, "Path to a MiniOS module configuration."},
            {nil, "list-groups", "k", nil, "Show effective module switches by group without building."},
            {"r", "run", "k", nil, "Boot the selected kernel in QEMU."},
            {"s", "system", "k", nil, "Boot ARM64 with a persistent disk and a VirtIO NIC."},
            {"g", "desktop", "k", nil, "Boot the ARM64 desktop with keyboard, tablet and a disk."},
            {"e", "uefi", "k", nil, "Boot Arm64 through the EFI System Partition."},
        }
    }
task_end()
