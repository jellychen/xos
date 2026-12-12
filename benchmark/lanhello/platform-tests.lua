-- Validate target selection separately from SDK availability and live network tests.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local module = import("components.lanhello.targets", {rootdir = os.curdir()})
    local function resolve(plat, name, toolchain, stub, available)
        local platform = common.xos_common_platform(plat, name, toolchain)
        return module.xos_lanhello_target(platform, stub, available)
    end

    -- Target OS, normalized system, required link libraries and optional SDK probe.
    local cases = {
        {"Windows", "windows", "ws2_32 iphlpapi bcrypt"},
        {"macOS", "macos", ""},
        {"Linux", "linux", "pthread"},
        {"Android", "android", "dl"},
        {"Wear OS", "android", "dl"},
        {"iOS", "ios", ""},
        {"iPadOS", "ios", ""},
        {"watchOS", "watchos"},
        {"tvOS", "tvos", ""},
        {"visionOS", "visionos", ""},
        {"HarmonyOS/OpenHarmony", "harmony", ""},
        {"HarmonyOS", "harmony", ""},
        {"OpenHarmony", "harmony", ""},
        {"FreeBSD", "freebsd", "pthread", true},
        {"NetBSD", "netbsd", "pthread", true},
        {"OpenBSD", "openbsd", "pthread", true},
        {"DragonFly BSD", "dragonfly", "pthread", true},
        {"BSD", "bsd", "pthread", true},
        {"Solaris", "solaris", "pthread socket nsl", true},
        {"AIX", "aix", "pthread ifaddrs", true},
        {"Haiku", "haiku", "network", true},
        {"Cygwin", "cygwin", "pthread", true},
        {"Emscripten", "emscripten"},
        {"WASI", "wasi"},
        {"Generic", "generic"},
        {"unrecognized", "generic"}
    }
    for _, case in ipairs(cases) do
        local name, system, links, probe = table.unpack(case)
        local build = resolve("cross", name, nil, false, true)
        assert(build.platform.system == system, name .. " normalized to " .. build.platform.system)
        assert(build.native == (links ~= nil), name .. " selected the wrong backend")
        assert(build.probe == (probe or false), name .. " selected the wrong SDK check")
        if links then
            assert(table.concat(build.links, " ") == links, name .. " link dependencies changed")
        end
        local missing = resolve("cross", name, nil, false, false)
        assert(missing.native == (build.native and not probe), name .. " ignored probe result")
        assert(not resolve("cross", name, nil, true, true).native, name .. " ignored forced stub")
    end

    local aliases = {
        mingw = "windows", macosx = "macos", android = "android", iphoneos = "ios",
        appletvos = "tvos", applexros = "visionos", watchos = "watchos", harmony = "harmony",
        bsd = "bsd", msys = "cygwin", wasm = "emscripten"
    }
    for plat, system in pairs(aliases) do
        local build = resolve(plat, "linux", nil, false, true)
        assert(build.platform.system == system, plat .. " followed an unrelated cross hint")
    end
    assert(resolve("bsd", "DragonFly BSD", nil, false, true).platform.system == "dragonfly")
    assert(resolve("cross", "linux", {"wasi"}, false, true).portable)
    assert(resolve("wasm", "", "wasi", false, true).platform.system == "wasi")
    print("LanHello target selection passed for %d OS names and Xmake aliases", #cases)
end
