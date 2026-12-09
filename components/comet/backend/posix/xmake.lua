rule("xos.comet.posix")
    on_load(function (target)
        local cross_os = target:is_plat("cross") and get_config("target_os")
        if target:is_plat("android", "harmony") or
            table.contains({"android", "harmony", "harmonyos", "ohos"}, cross_os) then
            target:add("syslinks", "dl", {public = true})
        else
            target:add("syslinks", "pthread", {public = true})
            if target:is_plat("netbsd") or cross_os == "netbsd" then
                target:add("syslinks", "kvm", {public = true})
            end
        end
    end)
rule_end()
