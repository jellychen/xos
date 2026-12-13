local family, version = XOS_GL_CONTEXT_SELECTED:match("^(%a+)(%d+)$")
local desktop = family == "gl" and tonumber(version) or 0
local embedded = family == "gles" and tonumber(version) or 0

target("gl-context-profiles")
    set_kind("binary")
    set_default(false)
    add_deps("gl-context")
    add_defines("XOS_GL=" .. desktop, "XOS_GLES=" .. embedded)
    add_files("profiles.cc")
target_end()

if is_plat("macosx") and ((desktop >= 10 and desktop <= 21) or (desktop >= 31 and desktop <= 41)) then
    target("gl-context-test")
        set_kind("binary")
        set_default(false)
        add_deps("gl-context")
        add_defines("XOS_GL=" .. desktop)
        add_frameworks("OpenGL")
        add_files("round-trip.cc")
    target_end()
end

local function add_state_test(name)
    target(name)
        set_kind("binary")
        set_default(false)
        add_deps("gl-context")
        add_includedirs("../../components/gl-context/" .. family .. "/" ..
            version:sub(1, 1) .. "." .. version:sub(2))
        add_files("es-state.cc")
    target_end()
end

add_state_test("gl-context-state")
if embedded >= 31 then
    add_state_test("gl-context-es-state")
end

if embedded >= 11 and is_plat("linux") then
    target("gl-context-test")
        set_kind("binary")
        set_default(false)
        add_deps("gl-context")
        add_defines("XOS_GLES=" .. embedded)
        add_syslinks("EGL", embedded == 11 and "GLESv1_CM" or "GLESv2", "dl")
        add_files("round-trip.cc")
    target_end()
end
