if os.projectdir() ~= path.absolute("../..", os.scriptdir()) then
    includes("../dll/xmake.lua")
end
includes("sdk.lua")

local wasm = is_plat("wasi", "wasm") or (is_plat("cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))

target("xcom")
    set_kind("static")
    set_languages("cxx20")
    set_exceptions(wasm and "no-cxx" or "cxx")
    add_deps("dll", "xcom_sdk")
    add_includedirs("../..", {public = true})
    add_files("registry.cc", "registry-service.cc")
    if is_plat("linux", "bsd") then
        add_syslinks("pthread", {public = true})
    elseif is_plat("android") then
        set_runtimes("c++_shared")
    end
target_end()

if is_plat("windows", "mingw", "linux", "macosx", "bsd") then
    target("xcom_idl")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        set_rundir("$(projectdir)")
        add_deps("xcom_sdk")
        add_files("tools/idl-main.cc", "tools/interface-spec.cc", "tools/generate.cc", "tools/project.cc",
            "tools/tool-files.cc", "../../common/json/parser.cc", "../../common/types/value.cc",
            "../../common/uuid/uuid.cc", "../../common/numerics/secure-random.cc")
        add_installfiles("../../common/json/nlohmann/(LICENSE.MIT)",
            {prefixdir = "share/xcom/licenses/nlohmann-json"})
        if is_plat("windows", "mingw") then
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
