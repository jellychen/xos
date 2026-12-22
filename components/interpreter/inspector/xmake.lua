if os.projectdir() == os.scriptdir() then
    set_project("inspector")
end

local build = XOS_INTERPRETER_TARGET
local inspector_headers = build.inspector_headers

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
    add_files("server.cc", "websocket.cc", "websocket-endpoint.cc", "websocket-peer.cc",
              "websocket-request.cc")
    add_files("../../../common/strings/base64.cc", "../../../common/strings/utf8.cc")
    if build.quickjs then
        add_files("quickjs-session.cc")
    else
        add_files("session.cc")
    end

    if inspector_headers then
        add_sysincludedirs(inspector_headers)
    end

    if is_plat("windows") then
        add_syslinks("ws2_32", {public = true})
        add_cxxflags("/Zc:__cplusplus", "/utf-8", {tools = {"cl", "clang_cl"}})
    elseif is_plat("linux") then
        add_syslinks("pthread", {public = true})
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
