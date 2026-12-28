target("me")
    add_files("*.cc")
    add_syslinks("psapi", "advapi32", "shell32", {public = true})
target_end()
