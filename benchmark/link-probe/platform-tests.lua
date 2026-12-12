-- Verify the Xmake selector independently of the installed SDKs.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local link_probe = import("components.link-probe.targets", {rootdir = os.curdir()})
    local function resolve(plat, name, stub, has_backend, toolchain)
        return link_probe.xos_link_probe_target(common.xos_common_platform,
            plat, name, toolchain, stub, has_backend)
    end

    local cases = {
        {"Windows", "windows"}, {"macOS", "darwin"}, {"Linux", "linux"},
        {"Android", "linux"}, {"Wear OS", "linux"}, {"iOS", "darwin"}, {"iPadOS", "darwin"},
        {"watchOS", "darwin"}, {"tvOS", "darwin"}, {"visionOS", "darwin"},
        {"HarmonyOS/OpenHarmony", "linux", "linux"}, {"HarmonyOS", "linux", "linux"},
        {"OpenHarmony", "linux", "linux"}, {"FreeBSD", "bsd", "bsd"},
        {"NetBSD", "bsd", "bsd"}, {"OpenBSD", "bsd", "bsd"}, {"DragonFly BSD", "bsd", "bsd"},
        {"BSD", "bsd", "bsd"}, {"posix", "bsd", "bsd"}, {"Solaris"}, {"AIX"}, {"Haiku"}, {"Cygwin"},
        {"Emscripten"}, {"WASI"}, {"Generic"}, {"unknown"}
    }
    for _, case in ipairs(cases) do
        local name, backend, probe = table.unpack(case)
        local target = resolve("cross", name, false, true)
        assert(target.backend == backend and target.probe == probe, name)
        assert(not resolve("cross", name, true, true).backend, name .. " ignored forced stub")
        if probe then
            assert(not resolve("cross", name, false, false).backend, name .. " ignored failed SDK probe")
        end
    end

    assert(resolve("bsd", "DragonFly BSD", false, true).backend == "bsd")
    assert(resolve("mingw", "Cygwin", false, false).backend == "windows")
    assert(resolve("xros", "", false, false).backend == "darwin")
    assert(not resolve("wasm", "Linux", false, true).backend)
    assert(resolve("cross", "Linux", false, true, {"wasi"}).platform.system == "wasi")
    print("Link Probe target selection passed for %d profiles and Xmake aliases", #cases)
end
