-- Run from the repository root with xmake lua benchmark/store/platform-tests.lua.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local store = import("components.store.targets", {rootdir = os.curdir()})
    local function resolve(engine, plat, name, stub, tools)
        local platform = common.xos_common_platform(plat, name, tools)
        return store.xos_store_target(platform, plat, engine, stub)
    end

    local cases = {
        {"Windows", "windows", "windows"}, {"macOS", "macos", "macosx"},
        {"Linux", "linux", "linux"}, {"Android", "android", "android"},
        {"Wear OS", "android", "android"}, {"iOS", "ios", "iphoneos"},
        {"iPadOS", "ios", "iphoneos"}, {"watchOS", "watchos", "watchos"},
        {"tvOS", "tvos", "appletvos"}, {"visionOS", "visionos", "applexros"},
        {"HarmonyOS/OpenHarmony", "harmony", "harmony"},
        {"FreeBSD", "freebsd"}, {"NetBSD", "netbsd"}, {"OpenBSD", "openbsd"},
        {"DragonFly BSD", "dragonfly"}, {"BSD", "bsd"}, {"Solaris", "solaris"},
        {"AIX", "aix"}, {"Haiku", "haiku"}, {"Cygwin", "cygwin"},
        {"Emscripten", "emscripten"}, {"WASI", "wasi"}, {"Generic", "generic"}
    }
    local portable = {emscripten = true, wasi = true, generic = true}
    for _, engine in ipairs({"leveldb", "sqlite3"}) do
        for _, case in ipairs(cases) do
            local name, system, plat = table.unpack(case)
            local label = engine .. " on " .. name
            local cross = resolve(engine, "cross", name)
            local patched = engine == "leveldb" and system == "windows"
            assert(cross.system == system and not cross.managed, label)
            assert(cross.probe == (not portable[system] and not patched), label .. " SDK check")
            local forced = resolve(engine, plat or "cross", name, true)
            assert(not forced.managed and not forced.probe, label .. " forced fallback")
            if plat then
                local build = resolve(engine, plat)
                local sdk = engine == "sqlite3" and system == "visionos"
                assert(build.system == system and build.managed == not sdk, label .. " package")
                assert(build.probe == sdk, label .. " platform SDK")
            end
        end
        assert(resolve(engine, "mingw").managed)
        assert(resolve(engine, "bsd", "DragonFly BSD").probe)
        assert(resolve(engine, "cross", "OpenHarmony").system == "harmony")
        assert(resolve(engine, "cross", "HarmonyOS").system == "harmony")
        assert(resolve(engine, "wasm").system == "emscripten")
        assert(resolve(engine, "cross", "linux", false, {"wasi"}).system == "wasi")
        local unknown = resolve(engine, "cross", "unknown")
        assert(not unknown.managed and not unknown.probe)
    end
    print("Store platform checks passed for both engines on %d targets", #cases)
end
