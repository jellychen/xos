if os.projectdir() == os.scriptdir() then
    set_project("gl-context")
end

option("gl_context_profile")
    set_default("config")
    set_showmenu(true)
    set_description("Override XOS_GL_CONTEXT_PROFILE in xmake.config.lua")
    set_values("config", "gl10", "gl11", "gl12", "gl13", "gl14", "gl15", "gl20", "gl21",
        "gl30", "gl31", "gl32", "gl33", "gl40", "gl41", "gl42", "gl43", "gl44", "gl45",
        "gl46", "gles11", "gles20", "gles30", "gles31", "gles32")
option_end()

local override = get_config("gl_context_profile")
XOS_GL_CONTEXT_SELECTED = override and override ~= "config" and override or XOS_GL_CONTEXT_PROFILE
local family, major, minor = XOS_GL_CONTEXT_SELECTED:match("^(%a+)(%d)(%d)$")
if not family or not os.isfile(path.join(os.scriptdir(), family, major .. "." .. minor,
        "xos-gl-profile.h")) then
    raise("Unsupported gl-context profile: %s", XOS_GL_CONTEXT_SELECTED)
end

target("gl-context")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_includedirs(family .. "/" .. major .. "." .. minor)
    add_headerfiles("(context.h)", {prefixdir = "components/gl-context"})
    add_files("context.cc")
target_end()
