local sdk = path.absolute("../..", os.scriptdir())

target("xcom_sdk")
    set_kind("headeronly")
    set_default(false)
    add_includedirs(path.join(sdk, "include"), {public = true})
    if is_plat("linux", "bsd") then
        add_syslinks("pthread", {public = true})
    end
target_end()

target("xcom")
    set_kind("headeronly")
    set_default(false)
    add_deps("xcom_sdk")
    add_linkdirs(path.join(sdk, "lib"), {public = true})
    add_links("xcom", "dll", {public = true})
    if is_plat("linux") then
        add_syslinks("dl", {public = true})
    end
target_end()
