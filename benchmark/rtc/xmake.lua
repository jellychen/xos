target("rtc-loopback")
    set_kind("binary")
    set_default(false)
    add_deps("rtc")
    if XOS_RTC_TARGET.stub then
        add_files("unsupported.cc")
        add_tests("unsupported", {run_timeout = 30000})
        local wasi = XOS_RTC_TARGET.system == "wasi"
        if wasi or XOS_RTC_TARGET.system == "emscripten" then
            local runner = path.join(os.scriptdir(), "../mimalloc/run-wasi.mjs")
            set_extension(wasi and ".wasm" or ".js")
            if wasi then
                set_exceptions("no-cxx")
            else
                add_ldflags("-sENVIRONMENT=node", {force = true})
            end
            on_test(function (target)
                import("lib.detect.find_tool")
                local node = assert(find_tool("node"), "Node.js is required for RTC WebAssembly tests")
                local args = {path.absolute(target:targetfile())}
                if wasi then
                    table.insert(args, 1, runner)
                end
                os.vrunv(node.program, args)
                return true
            end)
        end
        target_end()
        return
    end

    add_files("loopback.cc")
    if is_plat("windows") then
        set_runtimes("MT")
    end
    -- Bound the whole process, including worker shutdown after both calls.
    add_tests("loopback", {run_timeout = 120000})
    for _, mode in ipairs({"data", "voice", "video"}) do
        add_tests(mode, {runargs = mode, run_timeout = 120000})
    end
target_end()
