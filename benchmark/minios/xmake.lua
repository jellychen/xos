task("test-minios")
    set_category("test")
    on_run(function ()
        import("core.base.option")

        local script = path.join(os.projectdir(), "benchmark", "minios", "smoke.py")
        local arch = option.get("arch")
        local arguments = {script}
        if arch then
            table.insert(arguments, arch)
        end
        if option.get("network") then
            table.insert(arguments, "--network")
        end
        os.execv("python3", arguments)
    end)
    set_menu {
        usage = "xmake test-minios [options]",
        description = "Check MiniOS boot and serial I/O in QEMU.",
        options = {
            {"a", "arch", "kv", nil, "Test one architecture. Omit to test all architectures."},
            {"n", "network", "k", nil, "Verify the ARM64 VirtIO NIC through localhost UDP and TCP."},
        }
    }
task_end()
