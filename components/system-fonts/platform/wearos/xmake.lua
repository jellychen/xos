target("system-fonts")
    add_files("../android/files.cc")
    add_syslinks("android", {public = true})
target_end()
