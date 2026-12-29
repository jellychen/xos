local platform = XOS_DLL_TARGET
local interface = path.join(os.scriptdir(), "counter.xcom")
local reordered = path.join(os.scriptdir(), "reordered-counter.xcom")
local runner = path.join(os.scriptdir(), "../mimalloc/run-wasi.mjs")

if platform.native then
    target("xcom_fixture")
        set_kind("shared")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        set_symbols("hidden")
        add_deps("xcom_sdk")
        add_files("fixture.cc")
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
        if platform.name == "windows" then
            add_files("fixture.def")
        end
    target_end()
end

if platform.tools and platform.native then
    local fixtures = {"xcom_fixture"}
    for _, kind in ipairs({"foreign", "incompatible", "malformed", "data"}) do
        local name = "xcom_fixture_" .. kind
        table.insert(fixtures, name)
        target(name)
            set_kind("shared")
            set_default(false)
            set_languages("cxx20")
            set_symbols("hidden")
            add_deps("xcom_sdk")
            add_defines("XCOM_TEST_" .. kind:upper())
            add_files("invalid-plugin.cc")
            if platform.name == "windows" and (kind == "incompatible" or kind == "malformed") then
                add_files("fixture.def")
            end
        target_end()
    end

    target("xcom_loader_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("xcom")
        add_deps(fixtures, {inherit = false})
        add_files("loader-tests.cc")
        if is_plat("mingw") then
            add_ldflags("-municode", {force = true})
        end
        add_tests("loader", {timeout = 30})
        on_test(function (target)
            local args = {}
            for _, name in ipairs(fixtures) do
                table.insert(args, path.absolute(target:dep(name):targetfile()))
            end
            return os.execv(path.absolute(target:targetfile()), args) == 0
        end)
    target_end()
end

if platform.tools then
    target("xcom_benchmark")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("xcom")
        add_files("performance.cc")
        if is_plat("mingw") then
            add_ldflags("-municode", {force = true})
        end
    target_end()
end

target("xcom_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions(platform.wasm and "no-cxx" or "cxx")
    add_deps("xcom")
    add_files("tests.cc", "c-abi.c")
    if is_plat("mingw") then
        add_ldflags("-municode", {force = true})
    end
    add_files("fixture.cc", {defines = "XCOM_STATIC_MODULE=XcomLinkedCounter"})
    add_defines("XCOM_EXPECT_LOADER=" .. (platform.native and "1" or "0"))
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    if platform.native then
        add_deps("xcom_fixture", {inherit = false})
    end
    if platform.wasm then
        local wasi = platform.name == "wasi"
        set_extension(wasi and ".wasm" or ".js")
        if not wasi then
            add_ldflags("-sENVIRONMENT=node", {force = true})
        end
        add_tests("xcom", {timeout = 30})
        on_test(function (target)
            import("lib.detect.find_tool")
            local node = assert(find_tool("node"), "Node.js is required to run XCOM WebAssembly tests")
            local args = {path.absolute(target:targetfile())}
            if wasi then
                table.insert(args, 1, runner)
            end
            os.vrunv(node.program, args)
            return true
        end)
    elseif (platform.name == "generic" and get_config("arch") == os.arch()) or
           (platform.tools and not platform.native) then
        add_tests("xcom", {timeout = 30})
    elseif platform.tools then
        add_deps("xcom_inspect", "xcom_idl", {inherit = false})
        add_tests("xcom", {timeout = 30})
        on_test(function (target)
            local idl = path.absolute(target:dep("xcom_idl"):targetfile())
            if os.execv(idl, {"generate", interface, "--check"}) ~= 0 or
                    os.execv(idl, {"generate", reordered, "--check"}) ~= 0 then
                return false
            end
            local iid = os.iorunv(idl, {"iid", interface})
            local uuid = os.iorunv(idl, {"uuid"}):trim()
            if not iid:find("9fcc2d0e-22a6-49fb-b85d-2af78e549829", 1, true) or
                #uuid ~= 36 or uuid:sub(15, 15) ~= "4" or not uuid:sub(20, 20):find("[89ab]") then
                return false
            end
            local fixture = path.absolute(target:dep("xcom_fixture"):targetfile())
            if os.execv(path.absolute(target:targetfile()), {fixture}) ~= 0 then
                return false
            end
            local inspector = path.absolute(target:dep("xcom_inspect"):targetfile())
            local output = os.iorunv(inspector, {fixture})
            return output:find("d56e0c79-af31-4913-8de1-25c509156a09", 1, true) ~= nil and
                output:find("@xos.test/counter-alias;1", 1, true) ~= nil
        end)
    end
target_end()
