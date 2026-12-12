if not XOS_DLL_TARGET then
    includes("../dll/targets.lua")
end

target("xcom_sdk")
    set_kind("headeronly")
    set_default(false)
    add_includedirs("../..", {public = true})
    add_headerfiles("(abi.h)", "(atomic-xcom-ptr.h)", "(class-descriptor.h)", "(class-info.h)",
        "(component.h)", "(factory.h)", "(id.h)",
        "(interface-layout.h)", "(method-table.h)", "(module-image.h)",
        "(implements.h)", "(interface-id.h)", "(interface-ops.h)", "(interface-view.h)", "(interface.h)",
        "(loader.h)", "(module-descriptor.h)", "(registry.h)", "(status.h)", "(supports.h)", "(synchronized-implements.h)",
        "(system-support.h)", "(thread-model.h)", "(xcom-ptr.h)", "(xcom.h)",
        {prefixdir = "components/xcom"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    local configdir = "$(builddir)/$(plat)/$(arch)/$(mode)/xcom-config"
    set_configdir(configdir)
    set_configvar("XCOM_HAS_NATIVE_LOADER", XOS_DLL_TARGET.native and 1 or 0)
    add_configfiles("loader.lua.in")
    add_installfiles(configdir .. "/(loader.lua)", {prefixdir = "share/xcom"})
    add_installfiles("(sdk-import.lua)", "../dll/(targets.lua)", {prefixdir = "share/xcom"})
    add_installfiles("(XCOMConfig.cmake)", {prefixdir = "lib/cmake/XCOM"})
    add_installfiles("starter/(host.cc)", "starter/(plugin.cc)", "starter/(counter-impl.h)",
        "starter/(plugin.def)", "starter/(xmake.lua.in)", "starter/(CMakeLists.txt)",
        {prefixdir = "share/xcom/starter"})
    if XOS_DLL_TARGET.pthread then
        add_syslinks("pthread", {public = true})
    end
target_end()
