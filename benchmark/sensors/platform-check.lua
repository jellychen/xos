-- Run "xmake lua benchmark/sensors/platform-check.lua" from the repository root.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local sensors = import("components.sensors.platform", {rootdir = os.curdir()})
    local function check(plat, name, expected, tools)
        local profile, runtime = sensors.xos_sensors_platform(plat, name, tools,
            common.xos_common_platform)
        local label = plat .. "/" .. (name or "default")
        assert(profile == expected, label .. " resolved to " .. profile)
        assert(os.isfile("components/sensors/backend/" .. profile .. "/xmake.lua"),
            label .. " missing build profile")
        if profile == "wearos" then
            assert(runtime.system == "android")
        elseif profile == "ipados" then
            assert(runtime.system == "ios")
        end
    end

    local systems = {
        Windows = "windows", macOS = "macos", Linux = "linux",
        Android = "android", ["Wear OS"] = "wearos", iOS = "ios", iPadOS = "ipados",
        watchOS = "watchos", tvOS = "tvos", visionOS = "visionos",
        HarmonyOS = "harmonyos", OpenHarmony = "harmonyos", ["HarmonyOS/OpenHarmony"] = "harmonyos",
        FreeBSD = "freebsd", NetBSD = "netbsd", OpenBSD = "openbsd", ["DragonFly BSD"] = "dragonfly",
        BSD = "bsd", Solaris = "solaris", AIX = "aix", Haiku = "haiku", Cygwin = "cygwin",
        Emscripten = "emscripten", WASI = "wasi", Generic = "generic"
    }
    for name, system in pairs(systems) do
        check("cross", name, system)
        check(system, nil, system)
    end

    local aliases = {
        mingw = "windows", macosx = "macos", iphoneos = "ios", ios = "ios",
        appletvos = "tvos", applexros = "visionos", xros = "visionos",
        harmony = "harmonyos", ohos = "harmonyos", msys = "cygwin", wasm = "emscripten"
    }
    for plat, expected in pairs(aliases) do
        check(plat, "linux", expected)
    end
    check("bsd", "DragonFly BSD", "dragonfly")
    check("iphoneos", "iPadOS", "ipados")
    check("android", "Wear OS", "wearos")
    check("cross", "unknown", "generic")
    check("cross", "", "generic")
    check("cross", "linux", "wasi", {"wasi"})
    check("wasm", "WASI", "wasi")
    check("wasm", nil, "wasi", "wasi")
    print("Sensors platform selection passed")
end
