if os.projectdir() == os.scriptdir() then
    set_project("interpreter")
end

local build = XOS_INTERPRETER_TARGET
local sdk = build.sdk
local node_include = build.node_include
local node_library = build.node_library
local with_inspector = XOS_BUILD_INTERPRETER_INSPECTOR == true or
    (XOS_BUILD_INTERPRETER_INSPECTOR == nil and has_config("interpreter_inspector"))
if build.package then
    add_requires("v8 13.5.212.10", {system = false})
end

target("interpreter")
    add_files("system-support.cc")
    add_defines(
        "XOS_INTERPRETER_HAS_V8=" .. (build.native and not build.quickjs and "1" or "0"),
        "XOS_INTERPRETER_HAS_QUICKJS=" .. (build.quickjs and "1" or "0"), {public = true})
    add_headerfiles("(system-support.h)", {prefixdir = "components/interpreter"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    add_includedirs("../..", {public = true})
    if build.native then
        set_exceptions("cxx")
        add_deps("val", {public = true})
        add_headerfiles("(interpreter.h)", "(array-buffer.h)", "(binding.h)", "(class.h)", "(data-conversion.h)",
                        "(json.h)", "(memory-stats.h)", "(method-binding.h)", "(native-arguments.h)", "(native-call.h)",
                        "(object.h)", "(native-object.h)", "(script-exception.h)",
                        {prefixdir = "components/interpreter"})
        add_files("interpreter.cc", "bytecode.cc", "json.cc", "native-arguments.cc", "object.cc")
        if build.quickjs then
            add_files("quickjs/*.cc")
            if build.quickjs_sdk then
                add_sysincludedirs(path.join(build.quickjs_sdk, "include"))
                add_linkdirs(path.join(build.quickjs_sdk, "lib"), {public = true})
                add_links("qjs", {public = true})
            elseif build.quickjs_source then
                add_defines("XOS_QUICKJS_BUNDLED")
                if has_config("interpreter_quickjs_generational") then
                    add_defines("XOS_QUICKJS_GENERATIONAL_GC")
                end
                add_installfiles("quickjs/upstream/(LICENSE)", {prefixdir = "share/interpreter/licenses/quickjs-ng"})
                if with_inspector and build.inspector then
                    add_defines("XOS_QUICKJS_INSPECTOR")
                end
                set_languages("c11", "cxx20")
                add_sysincludedirs("quickjs/upstream")
                add_files("quickjs/upstream/quickjs.c", "quickjs/upstream/dtoa.c",
                          "quickjs/upstream/libregexp.c", "quickjs/upstream/libunicode.c")
                add_defines("_GNU_SOURCE")
                add_cflags("-funsigned-char", {tools = {"gcc", "clang"}})
                if is_plat("windows") then
                    add_defines("WIN32_LEAN_AND_MEAN", "_WIN32_WINNT=0x0601",
                                "_CRT_SECURE_NO_WARNINGS", "_CRT_NONSTDC_NO_DEPRECATE")
                    add_cflags("/J", "/experimental:c11atomics", {tools = "cl"})
                end
            end
            if is_plat("linux") then
                add_syslinks("m", "pthread", {public = true})
            end
        else
            add_files("runtime.cc", "native-instance.cc", "object-handle.cc", "value-conversion.cc")
        end

        on_load(function (target)
            if node_include then
                local config = io.readfile(path.join(node_include, "config.gypi"))
                if config:match([=[['"]v8_enable_pointer_compression['"]%s*:%s*1]=]) then
                    target:add("defines", "V8_COMPRESS_POINTERS")
                end
                if config:match([=[['"]v8_enable_sandbox['"]%s*:%s*1]=]) then
                    target:add("defines", "V8_ENABLE_SANDBOX")
                end
            end
        end)

        if sdk then
            add_sysincludedirs(path.join(sdk, "include"))
            add_linkdirs(path.join(sdk, "lib"), {public = true})
            add_links(table.unpack((get_config("interpreter_v8_libs") or "v8_monolith"):split(",")),
                      {public = true})
            local definitions = get_config("interpreter_v8_defines")
            if definitions and definitions ~= "" then
                add_defines(table.unpack(definitions:split(",")))
            end
            if is_plat("linux") then
                add_syslinks("pthread", "dl", {public = true})
            elseif is_plat("windows") then
                add_syslinks("user32", "winmm", "advapi32", "dbghelp", "shlwapi", {public = true})
            end
        elseif node_include then
            add_sysincludedirs(node_include)
            add_linkdirs(path.directory(node_library), {public = true})
            add_links(path.filename(node_library):match("^lib(.+)%.dylib$"), {public = true})
        elseif build.package then
            add_packages("v8", {public = true})
        end
        if is_plat("windows") then
            add_cxxflags("/Zc:__cplusplus")
        end
    else
        add_headerfiles("unsupported/(interpreter.h)", {prefixdir = "components/interpreter"})
    end
target_end()

if build.quickjs and is_plat("windows", "macosx", "linux") then
    for _, operation in ipairs({"compile", "run"}) do
        target("qjs_" .. operation)
            set_kind("binary")
            set_default(false)
            set_exceptions("cxx")
            add_files("quickjs/tools/" .. operation .. ".cc")
            if operation == "run" and XOS_COMPONENTS["interpreter-binding"] then
                add_deps("interpreter-binding")
                add_defines("XOS_QJS_TOOL_BINDINGS")
            else
                add_deps("interpreter")
            end
            add_installfiles("quickjs/upstream/(LICENSE)", {prefixdir = "share/interpreter/licenses/quickjs-ng"})
        target_end()
    end
end

if with_inspector then
    includes("inspector/xmake.lua")
end
