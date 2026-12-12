local sdk = path.absolute("../..", os.scriptdir())
includes("targets.lua")
local capability = path.join(os.scriptdir(), "loader.lua")
if os.isfile(capability) then
    includes("loader.lua")
end
if XCOM_HAS_NATIVE_LOADER == 0 then
    XOS_DLL_TARGET.native = false
    XOS_DLL_TARGET.static_plugin = true
    XOS_DLL_TARGET.link_dl = false
end

target("xcom_sdk")
    set_kind("headeronly")
    set_default(false)
    add_includedirs(path.join(sdk, "include"), {public = true})
    if XOS_DLL_TARGET.pthread then
        add_syslinks("pthread", {public = true})
    end
target_end()

target("xcom")
    set_kind("headeronly")
    set_default(false)
    add_deps("xcom_sdk")
    add_linkdirs(path.join(sdk, "lib"), {public = true})
    add_links("xcom", "dll", {public = true})
    if XOS_DLL_TARGET.link_dl then
        add_syslinks("dl", {public = true})
    end
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
target_end()
