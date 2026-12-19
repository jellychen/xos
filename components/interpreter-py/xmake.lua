local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("interpreter-py")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    includes("options.lua")
end

-- Ask one installation for both headers and libraries. PATH may contain several minor versions.
local python = get_config("interpreter_py_python")
local shared = has_config("interpreter_py_shared") or
    (standalone and get_config("interpreter_py_shared") ~= false)
local query = [[
import os, sys
try:
    from sysconfig import get_config_var as get
except ImportError:
    from distutils.sysconfig import get_config_var as get
if sys.version_info[0] != 3 or get("Py_GIL_DISABLED"):
    sys.exit("interpreter-py requires a GIL-enabled CPython 3 installation")
root = getattr(sys, "base_prefix", sys.prefix)
if os.name == "nt":
    include = os.path.join(root, "include")
    lib = os.path.join(root, "libs")
    name = "python%d%d" % sys.version_info[:2]
else:
    include = get("INCLUDEPY")
    lib = get("LIBDIR")
    name = "python" + get("VERSION") + (get("ABIFLAGS") or "")
print(include)
print(lib)
print(name)
print(sys.executable)
]]

target("interpreter-py")
    set_kind(shared and "shared" or "static")
    set_exceptions("cxx")
    if shared and is_plat("windows") then
        add_rules("utils.symbols.export_all", {export_classes = true})
    elseif is_mode("release") then
        set_policy("build.optimization.lto", true)
    end
    add_includedirs("../..", {public = true})
    add_headerfiles("(*.h)", {prefixdir = "components/interpreter-py"})
    add_files("*.cc")
    if standalone then
        before_build(function (target)
            -- xmake 3.1 emits /./ dependency paths for sources at the project root.
            os.mkdir(target:dependir())
        end)
    end
    on_load(function (target)
        local program = python
        if not program or program == "" then
            program = is_host("windows") and "python" or "python3"
        end
        local paths = os.iorunv(program, {"-c", query}):trim():split("\n")
        local include, lib, name, executable = paths[1]:trim(), paths[2]:trim(),
                                                paths[3]:trim(), paths[4]:trim()
        assert(os.isfile(path.join(include, "Python.h")),
               "Missing CPython development headers in " .. include)
        target:add("sysincludedirs", include)
        target:add("defines", 'XOS_PYTHON_EXECUTABLE="' .. executable:gsub("\\", "/") .. '"')
        -- A static archive forwards the link input to xmake. A shared library resolves
        -- it privately so a separately compiled host links just interpreter-py.
        local visibility = {public = target:is_static()}
        target:add("linkdirs", lib, visibility)
        target:add("links", name, visibility)
        if not target:is_plat("windows") then
            local frameworks = lib:match("^(.*)/[^/]+%.framework/")
            target:add("rpathdirs", frameworks or lib, visibility)
        end
    end)
target_end()

if standalone then
    includes("../../benchmark/interpreter-py/xmake.lua")
end
