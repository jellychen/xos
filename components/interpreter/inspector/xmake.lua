local http_sdk = get_config("interpreter_civetweb_root")
local use_sdk = http_sdk and http_sdk ~= ""
local inspector_headers = get_config("interpreter_inspector_headers")

if not use_sdk then
    add_requires("civetweb v1.15", {system = false})
end

target("interpreter_inspector")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/interpreter/inspector"})
    add_headerfiles("../../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_exceptions("cxx")
    add_deps("interpreter", {public = true})
    add_headerfiles("(server.h)", "(server-options.h)",
                    {prefixdir = "components/interpreter/inspector"})
    add_files("server.cc", "session.cc", "transport.cc")

    if inspector_headers and inspector_headers ~= "" then
        add_sysincludedirs(inspector_headers)
    end
    if use_sdk then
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
