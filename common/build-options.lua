-- Shared configuration for Common and its standalone consumers.

option("target_os")
    set_default("")
    set_showmenu(true)
    set_description("Name the target OS when configuring a generic cross toolchain")
option_end()

option("tbb_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing oneTBB installation for modules with oneTBB enabled")
option_end()

option("common_onetbb")
    set_default(false)
    set_showmenu(true)
    set_description("Build Common parallel algorithms with the oneTBB package")
option_end()
