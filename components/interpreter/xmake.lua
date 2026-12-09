local desktop = is_plat("macosx", "linux", "windows")
local sdk = get_config("interpreter_v8_root")
local use_sdk = sdk and sdk ~= ""
local node_include
local node_library

if not use_sdk and is_plat("macosx") then
    -- Homebrew also ships V8 headers and a versioned shared library in its Node package.
    local prefix = is_arch("arm64") and "/opt/homebrew" or "/usr/local"
    local node = path.join(prefix, "opt", "node")
    local include = path.join(node, "include", "node")
    local libraries = os.files(path.join(node, "lib", "libnode.*.dylib"))
    if #libraries == 1 and os.isfile(path.join(include, "v8.h")) and
       os.isfile(path.join(include, "config.gypi")) then
        node_include = include
        node_library = libraries[1]
    end
end

local use_package = desktop and not use_sdk and not is_plat("macosx")
if use_package then
    add_requires("v8 13.5.212.10", {system = false})
end

target("interpreter")
    add_files("system-support.cc")
    if desktop then
        add_defines("XOS_INTERPRETER_DESKTOP")
    end
    add_headerfiles("(system-support.h)", {prefixdir = "components/interpreter"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_exceptions("cxx")
    add_deps("val", {public = true})
    add_includedirs("../..", {public = true})
    add_headerfiles("(interpreter.h)", "(binding.h)", "(class.h)", "(data-conversion.h)",
                    "(json.h)", "(memory-stats.h)", "(method-binding.h)", "(native-arguments.h)", "(native-call.h)",
                    "(object.h)", "(native-object.h)", "(script-exception.h)",
                    {prefixdir = "components/interpreter"})
    add_files("interpreter.cc", "json.cc", "runtime.cc", "native-arguments.cc", "native-instance.cc",
              "object.cc", "object-handle.cc", "value-conversion.cc")

    on_load(function (target)
        if not desktop then
            raise("The interpreter targets macOS, Linux and Windows.")
        end
        if use_sdk and not os.isfile(path.join(sdk, "include", "v8.h")) then
            raise("The V8 SDK must contain include/v8.h.")
        end
        if node_include then
            local config = io.readfile(path.join(node_include, "config.gypi"))
            if config:match([=[['"]v8_enable_pointer_compression['"]%s*:%s*1]=]) then
                target:add("defines", "V8_COMPRESS_POINTERS")
            end
            if config:match([=[['"]v8_enable_sandbox['"]%s*:%s*1]=]) then
                target:add("defines", "V8_ENABLE_SANDBOX")
            end
        elseif not use_sdk and not use_package then
            raise("Install Homebrew Node (brew install node) or configure --interpreter_v8_root=<V8 SDK>.")
        end
    end)

    if use_sdk then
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
    elseif use_package then
        add_packages("v8", {public = true})
    end
    if is_plat("windows") then
        add_cxxflags("/Zc:__cplusplus")
    end
target_end()

if XOS_BUILD_INTERPRETER_INSPECTOR == true or
   (XOS_BUILD_INTERPRETER_INSPECTOR == nil and has_config("interpreter_inspector")) then
    includes("inspector/xmake.lua")
end
