local host_loader = is_plat("windows", "mingw", "linux", "macosx", "bsd")
local interface = path.join(os.scriptdir(), "counter.xcom")
local wasm = is_plat("wasi", "wasm") or (is_plat("cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))

if host_loader then
    target("xcom_fixture")
        set_kind("shared")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        set_symbols("hidden")
        add_deps("xcom_sdk")
        add_files("fixture.cc")
        if is_plat("windows", "mingw") then
            add_files("fixture.def")
        end
    target_end()

    target("xcom_benchmark")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("xcom")
        add_files("performance.cc")
    target_end()
end

target("xcom_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions(wasm and "no-cxx" or "cxx")
    add_deps("xcom")
    add_files("tests.cc", "c-abi.c")
    if host_loader then
        add_deps("xcom_fixture", "xcom_inspect", "xcom_idl", {inherit = false})
        add_tests("xcom", {timeout = 30})
        on_test(function (target)
            local idl = path.absolute(target:dep("xcom_idl"):targetfile())
            if os.execv(idl, {"generate", interface, "--check"}) ~= 0 then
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
