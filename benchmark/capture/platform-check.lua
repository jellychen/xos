-- Run with "xmake lua benchmark/capture/platform-check.lua" from the repository root.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local capture = import("components.capture.targets", {rootdir = os.curdir()})
    local function check(plat, name, system, expected, options)
        options = options or {}
        local platform = common.xos_common_platform(plat, name, options.tools)
        local profile = capture.xos_capture_target(plat, platform, {
            common = options.common ~= false, ffmpeg = options.sdk == true, stub = options.stub == true,
            use_ffmpeg = options.use_ffmpeg
        })
        local label = plat .. "/" .. (name or "default")
        assert(profile.system == system, label .. " system")
        assert(profile.stub == (expected == "stub"), label .. " backend")
        assert(profile.encoding == (expected == "encoded"), label .. " file output")
        assert(profile.apple == (not profile.stub and platform.apple), label .. " Apple frameworks")
        assert(profile.desktop == (not profile.stub and not platform.apple and system ~= "android"
            and system ~= "harmony"), label .. " desktop input")
    end
    for _, pair in ipairs({{"windows", "windows"}, {"mingw", "windows"}, {"macosx", "macos"},
        {"linux", "linux"}, {"android", "android"}, {"iphoneos", "ios"}}) do
        check(pair[1], nil, pair[2], "encoded")
        check(pair[1], nil, pair[2], "stub", {stub = true, sdk = true})
        check(pair[1], nil, pair[2], "raw", {use_ffmpeg = false, sdk = true})
    end
    check("android", "Wear OS", "android", "encoded")
    check("iphoneos", "iPadOS", "ios", "encoded")
    check("watchos", nil, "watchos", "raw", {sdk = true})
    check("macosx", nil, "macos", "raw", {common = false})
    for _, pair in ipairs({{"appletvos", "tvos"}, {"applexros", "visionos"}, {"harmony", "harmony"}}) do
        check(pair[1], nil, pair[2], "raw")
        check(pair[1], nil, pair[2], "encoded", {sdk = true})
    end
    for _, name in ipairs({"HarmonyOS", "OpenHarmony", "HarmonyOS/OpenHarmony"}) do
        check("harmony", name, "harmony", "raw")
        check("cross", name, "harmony", "stub")
    end
    for _, name in ipairs({"FreeBSD", "NetBSD", "OpenBSD", "DragonFly BSD", "BSD"}) do
        local system = name == "DragonFly BSD" and "dragonfly" or name:lower()
        check("bsd", name, system, "raw")
        check("cross", name, system, "stub")
        check("bsd", name, system, "encoded", {sdk = true})
        check("cross", name, system, "encoded", {sdk = true})
    end
    for _, name in ipairs({"Solaris", "AIX", "Haiku", "Cygwin"}) do
        check("cross", name, name:lower(), "stub")
        check("cross", name, name:lower(), "encoded", {sdk = true})
    end
    for _, name in ipairs({"Emscripten", "WASI", "Generic"}) do
        check("cross", name, name:lower(), "stub", {sdk = true})
    end
    check("wasm", nil, "emscripten", "stub")
    check("wasm", nil, "wasi", "stub", {tools = {"wasi"}})
    check("cross", "unknown", "generic", "stub")
    print("Capture platform selection checks passed")
end
