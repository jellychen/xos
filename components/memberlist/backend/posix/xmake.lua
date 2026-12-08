target("memberlist")
    add_defines("XOS_MEMBERLIST_NATIVE")
    add_files("entropy.cc", "../socket-transport.cc", "socket-platform.cc")
    local os_name = is_plat("cross") and get_config("target_os") or get_config("plat")
    if os_name == "haiku" then
        add_syslinks("network")
    elseif os_name == "solaris" then
        add_syslinks("socket", "nsl")
    end
target_end()
