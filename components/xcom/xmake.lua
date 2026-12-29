if os.projectdir() == os.scriptdir() then
    set_project("xcom")
end

if os.projectdir() ~= path.absolute("../..", os.scriptdir()) then
    includes("../dll/xmake.lua")
end
includes("sdk.lua")

local platform = XOS_DLL_TARGET

target("xcom")
    set_kind(XOS_POCKET_SHARED and "shared" or "static")
    set_languages("cxx20")
    set_exceptions(platform.wasm and "no-cxx" or "cxx")
    add_deps("dll", "xcom_sdk")
    add_includedirs("../..", {public = true})
    add_files("loader.cc", "registry.cc", "registry-service.cc", "system-support.cc")
    if platform.mobile then
        add_cxflags("-fPIC")
    end
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
target_end()

if platform.tools then
    target("xcom_idl")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_cxxflags("/utf-8", {tools = "cl"})
        set_exceptions("cxx")
        set_rundir("$(projectdir)")
        add_deps("xcom_sdk")
        add_files("tools/idl-main.cc", "tools/interface-spec.cc", "tools/generate.cc", "tools/project.cc",
            "tools/tool-files.cc", "../../common/json/parser.cc", "../../common/types/value.cc",
            "../../common/uuid/uuid.cc", "../../common/uuid/name.cc", "../../common/uuid/value.cc",
            "../../common/numerics/secure-random.cc")
        add_installfiles("../../common/json/nlohmann/(LICENSE.MIT)",
            {prefixdir = "share/xcom/licenses/nlohmann-json"})
        if is_plat("windows", "mingw") then
            add_defines("NOMINMAX")
            add_syslinks("bcrypt")
        end
        if is_plat("mingw") then
            add_ldflags("-municode", {force = true})
        end
    target_end()

    target("xcom_inspect")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_cxxflags("/utf-8", {tools = "cl"})
        set_exceptions("cxx")
        set_rundir("$(projectdir)")
        add_deps("xcom")
        add_files("tools/inspect.cc", "../../common/json/writer.cc", "../../common/strings/utf8.cc",
            "../../common/types/value.cc")
        add_installfiles("../../common/json/nlohmann/(LICENSE.MIT)",
            {prefixdir = "share/xcom/licenses/nlohmann-json"})
        if is_plat("mingw") then
            add_ldflags("-municode", {force = true})
        end
    target_end()
end
