rule("xos.comet.windows")
    on_load(function (target)
        target:add("defines", "WIN32_LEAN_AND_MEAN", "NOMINMAX")
        target:add("syslinks", "ws2_32", "iphlpapi", "userenv", "psapi", "advapi32",
                   "dbghelp", "ole32", "shell32", "user32", {public = true})
    end)
rule_end()
