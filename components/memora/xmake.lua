local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("memora")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    if os.isfile(path.join(os.scriptdir(), "../../xmake.config.lua")) then
        includes("../../xmake.config.lua")
    end
end

local mode = XOS_MEMORA_THREAD_MODE
if mode == nil then
    mode = "auto"
end

option("memora_single_thread")
    set_default("auto")
    set_showmenu(true)
    set_description("Override XOS_MEMORA_THREAD_MODE in xmake.config.lua (y: single, n: multi)")
option_end()

option("memora_explicit_index")
    set_default(false)
    set_showmenu(true)
    set_description("Force explicit slot indices instead of platform defaults")
option_end()

-- Resolve the file on every configuration pass, including builds with a cached option.
local override = get_config("memora_single_thread")
if type(override) == "boolean" then
    XOS_MEMORA_SINGLE_THREAD = override
else
    XOS_MEMORA_SINGLE_THREAD = mode == "single" or
        (mode == "auto" and is_plat("wasm", "wasi", "emscripten"))
end

target("memora")
    set_kind("static")
    if mode ~= "auto" and mode ~= "single" and mode ~= "multi" then
        on_load(function ()
            raise("Invalid XOS_MEMORA_THREAD_MODE in xmake.config.lua. Use auto, single or multi.")
        end)
    end
    set_languages("cxx20")
    add_files("parallel-marker.cc", "mark-team.cc", "heap.cc", "marker.cc", "native-scope.cc", "thread.cc")
    add_headerfiles("(*.h)", {prefixdir = "components/memora"})
    add_includedirs("../..", {public = true})
    if has_config("memora_explicit_index") then
        add_defines("MEMORA_EXPLICIT_INDEX=1", {public = true})
    end
    if XOS_MEMORA_SINGLE_THREAD then
        add_defines("MEMORA_SINGLE_THREAD=1", {public = true})
    else
        add_defines("MEMORA_SINGLE_THREAD=0", {public = true})
        if is_plat("linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "aix",
                   "solaris", "cygwin", "msys") then
            add_syslinks("pthread", {public = true})
        end
    end
target_end()

if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/memora/xmake.lua")) then
    includes("../../benchmark/memora/xmake.lua")
end
