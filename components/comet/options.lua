option("comet")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the native asynchronous TCP/KCP push library")
option_end()

option("comet_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only Comet and its loopback tests")
option_end()

option("comet_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build the unsupported Comet API without native dependencies")
option_end()

for _, dependency in ipairs({"libuv", "lz4", "kcp"}) do
    option("comet_" .. dependency .. "_root")
        set_default("")
        set_showmenu(true)
        set_description("Use an installed " .. dependency .. " SDK for the Comet target")
    option_end()
end
