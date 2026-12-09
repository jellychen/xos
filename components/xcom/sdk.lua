target("xcom_sdk")
    set_kind("headeronly")
    set_default(false)
    add_includedirs("../..", {public = true})
    add_headerfiles("(abi.h)", "(atomic-xcom-ptr.h)", "(class-descriptor.h)", "(class-info.h)",
        "(component.h)", "(factory.h)", "(id.h)",
        "(implements.h)", "(interface-id.h)", "(interface-ops.h)", "(interface-view.h)", "(interface.h)",
        "(module-descriptor.h)", "(registry.h)", "(status.h)", "(supports.h)", "(synchronized-implements.h)",
        "(thread-model.h)", "(xcom-ptr.h)", "(xcom.h)",
        {prefixdir = "components/xcom"})
    add_installfiles("(sdk-import.lua)", {prefixdir = "share/xcom"})
    add_installfiles("(XCOMConfig.cmake)", {prefixdir = "lib/cmake/XCOM"})
    add_installfiles("starter/(host.cc)", "starter/(plugin.cc)", "starter/(counter-impl.h)",
        "starter/(plugin.def)", "starter/(xmake.lua.in)", "starter/(CMakeLists.txt)",
        {prefixdir = "share/xcom/starter"})
    if is_plat("linux", "bsd") then
        add_syslinks("pthread", {public = true})
    end
target_end()
