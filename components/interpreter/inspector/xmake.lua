if os.projectdir() == os.scriptdir() then
    set_project("inspector")
end

local build = XOS_INTERPRETER_TARGET
local http_sdk = build.civetweb
local inspector_headers = build.inspector_headers

if build.inspector and not http_sdk then
    add_requires("civetweb v1.15", {system = false})
end

target("inspector")
    add_files("system-support.cc")
    add_defines("XOS_INTERPRETER_HAS_INSPECTOR=" .. (build.inspector and "1" or "0"), {public = true})
    add_headerfiles("(system-support.h)", {prefixdir = "components/interpreter/inspector"})
    add_headerfiles("../../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    add_includedirs("../../..", {public = true})
    add_deps("interpreter", {public = true})
    if not build.inspector then
        target_end()
        return
    end
    set_exceptions("cxx")
    add_headerfiles("(server.h)", "(server-options.h)",
                    {prefixdir = "components/interpreter/inspector"})
    add_files("server.cc", "transport.cc")
    if build.quickjs then
        add_files("quickjs-session.cc")
    else
        add_files("session.cc")
    end

    if inspector_headers then
        add_sysincludedirs(inspector_headers)
    end
    if http_sdk then
        add_sysincludedirs(path.join(http_sdk, "include"))
        add_linkdirs(path.join(http_sdk, "lib"), {public = true})
        add_links("civetweb", {public = true})
        if is_plat("windows") then
            add_syslinks("ws2_32", {public = true})
        elseif is_plat("linux") then
            add_syslinks("pthread", "dl", {public = true})
        end
    else
        add_packages("civetweb", {public = true})
    end

    if is_plat("windows") then
        add_cxxflags("/Zc:__cplusplus")
    end

    on_config(function (target)
        local engine = target:dep("interpreter")
        for _, include in ipairs(engine:get("sysincludedirs") or {}) do
            target:add("sysincludedirs", include)
        end
        for _, define in ipairs(engine:get("defines") or {}) do
            target:add("defines", define)
        end
    end)
target_end()
