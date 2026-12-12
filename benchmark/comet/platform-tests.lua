-- Exercise target routing without requiring a native SDK for every operating system.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local comet = import("components.comet.targets", {rootdir = os.curdir()})
    local function resolve(plat, name, toolchains, stub, api)
        return comet.xos_comet_target(common.xos_common_platform, plat, name, toolchains, stub, api)
    end

    -- A missing link list means that even a complete SDK must not select native sockets.
    local cases = {
        {"Windows", "windows", "ws2_32 iphlpapi userenv psapi advapi32 dbghelp ole32 shell32 user32 uuid"},
        {"macOS", "macos", ""},
        {"Linux", "linux", "pthread dl rt m"},
        {"Android", "android", "dl"},
        {"Wear OS", "android", "dl"},
        {"iOS", "ios", ""},
        {"iPadOS", "ios", ""},
        {"watchOS", "watchos"},
        {"tvOS", "tvos", ""},
        {"visionOS", "visionos", ""},
        {"HarmonyOS/OpenHarmony", "harmony", "dl"},
        {"FreeBSD", "freebsd", "pthread m"},
        {"NetBSD", "netbsd", "pthread m kvm"},
        {"OpenBSD", "openbsd", "pthread m"},
        {"DragonFly BSD", "dragonfly", "pthread m"},
        {"BSD", "bsd", "pthread m"},
        {"Solaris", "solaris", "pthread kstat nsl sendfile socket rt"},
        {"AIX", "aix", "pthread perfstat"},
        {"Haiku", "haiku", "bsd network"},
        {"Cygwin", "cygwin", "pthread"},
        {"Emscripten", "emscripten"},
        {"WASI", "wasi"},
        {"Generic", "generic"}
    }
    for _, case in ipairs(cases) do
        local name, system, links = table.unpack(case)
        local build = resolve("cross", name)
        assert(build.system == system, name .. " resolved to " .. build.system)
        assert(build.candidate == (links ~= nil), name .. " selected the wrong backend")
        assert(not build.managed, name .. " attempted package installation for a cross toolchain")
        if links then
            assert(table.concat(build.links, " ") == links, name .. " used unexpected system libraries")
        end
        assert(not resolve("cross", name, nil, true).candidate, name .. " ignored the forced stub")
    end

    for plat, system in pairs({
        mingw = "windows", macosx = "macos", linux = "linux", android = "android",
        iphoneos = "ios", appletvos = "tvos", applexros = "visionos"
    }) do
        assert(resolve(plat, "generic").system == system and resolve(plat).managed, plat)
        assert(not resolve(plat, nil, nil, true).managed, plat .. " forced stub resolved packages")
    end
    for name, system in pairs({
        xros = "visionos", OpenHarmony = "harmony", HarmonyOS = "harmony", ohos = "harmony",
        ["Wear-OS"] = "android", ["DragonFly_BSD"] = "dragonfly", SunOS = "solaris", msys = "cygwin"
    }) do
        assert(resolve("cross", name).system == system, name)
    end
    assert(not resolve("android", nil, nil, false, "23").managed)
    assert(resolve("android", nil, nil, false, "24").managed)
    assert(resolve("harmony", "windows").system == "harmony")
    assert(resolve("bsd", "NetBSD").system == "netbsd")
    assert(resolve("bsd", "linux").system == "bsd")
    assert(not resolve("watchos", "macos").candidate)
    assert(not resolve("cross", "unknown").candidate)
    assert(not resolve("cross", "").candidate)
    assert(resolve("wasm", "linux").system == "emscripten")
    assert(resolve("cross", "linux", {"wasi"}).system == "wasi")
    assert(resolve("wasm", "", "wasi").system == "wasi")
    print("Comet target selection passed for %d platforms and their aliases", #cases)
end
