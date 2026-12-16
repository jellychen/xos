target("hardware-code")
    add_files("identity.cc", "firmware.cc")
    add_syslinks("advapi32")
target_end()
