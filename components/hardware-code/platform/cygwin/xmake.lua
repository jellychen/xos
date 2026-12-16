target("hardware-code")
    add_files("../windows/identity.cc", "../windows/firmware.cc")
    add_syslinks("advapi32")
target_end()
