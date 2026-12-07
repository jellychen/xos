set_project("dll_sdk_consumer")
set_languages("cxx20")
add_rules("mode.release")

local sdk = path.join(os.scriptdir(), "..", "relocated SDK")

target("dll_sdk_consumer")
    set_kind("binary")
    add_files("dll-tests.cc")
    add_includedirs(path.join(sdk, "include"))
    add_linkdirs(path.join(sdk, "lib"))
    add_links("dll")
    if is_plat("linux") then
        add_syslinks("dl", "pthread")
    end
target_end()
