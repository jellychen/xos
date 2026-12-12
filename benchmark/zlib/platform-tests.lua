-- Exercise target selection without using the host SDK to simulate target libraries.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local module = import("components.zlib.targets", {rootdir = os.curdir()})
    local function resolve(plat, name, options, toolchain)
        local platform = common.xos_common_platform(plat, name, toolchain)
        options = options or {}
        options.common = true
        options.root = options.root or ""
        return module.xos_zlib_target(plat, platform, options)
    end

    local systems = {
        Windows = "windows", macOS = "macos", Linux = "linux", Android = "android",
        ["Wear OS"] = "android", iOS = "ios", iPadOS = "ios", watchOS = "watchos",
        tvOS = "tvos", visionOS = "visionos", ["HarmonyOS/OpenHarmony"] = "harmony",
        HarmonyOS = "harmony", OpenHarmony = "harmony", FreeBSD = "freebsd",
        NetBSD = "netbsd", OpenBSD = "openbsd", ["DragonFly BSD"] = "dragonfly",
        BSD = "bsd", Solaris = "solaris", AIX = "aix", Haiku = "haiku", Cygwin = "cygwin",
        Emscripten = "emscripten", WASI = "wasi", Generic = "generic", unknown = "generic"
    }
    for name, system in pairs(systems) do
        local target = resolve("cross", name)
        local portable = system == "generic" or system == "wasi"
        assert(target.platform.system == system, name .. " normalized incorrectly")
        assert(target.portable == portable and target.probe ~= portable, name .. " probe mismatch")
        assert(not target.managed and not target.workers, name .. " requires host dependencies")
        local stub = resolve("cross", name, {stub = true, workers = true})
        assert(not stub.managed and not stub.probe and not stub.workers, name .. " ignored stub")
    end

    for _, plat in ipairs({"windows", "mingw", "macosx", "linux"}) do
        local target = resolve(plat)
        assert(target.managed and target.workers and not target.probe)
        assert(target.zlib_link == (plat == "windows" and "zlib" or "z"))
        local sdk = resolve(plat, nil, {root = "sdk", workers = false})
        assert(sdk.probe and not sdk.managed and not sdk.workers)
        local stub = resolve(plat, nil, {stub = true})
        assert(not stub.workers and not stub.managed and not stub.probe)
    end
    for _, plat in ipairs({"iphoneos", "watchos", "appletvos", "applexros", "android",
                           "harmony", "bsd", "wasm"}) do
        assert(resolve(plat).probe, plat .. " skipped SDK checks")
    end
    assert(resolve("wasm", nil, {workers = true}, "wasi").portable)
    assert(not resolve("wasm", nil, {workers = true}).workers)
    assert(resolve("cross", "Android", {workers = true}).workers)
    print("zlib platform selection passed")
end
