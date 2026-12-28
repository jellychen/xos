target("system-fonts")
    add_files("files.cc")
    add_syslinks("shell32", {public = true})
target_end()
