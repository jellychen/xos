-- Run with "xmake lua benchmark/av/platform-check.lua" from the repository root.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local net = import("components.net.targets", {rootdir = os.curdir()})
    local av = import("components.av.targets", {rootdir = os.curdir()})
    local function check(plat, name, options, stub, sync_only)
        local target = common.xos_common_platform(plat, name, options.tools)
        local transport = net.xos_net_target(plat, target, options)
        local profile = av.xos_av_target(plat, transport, options)
        local label = plat .. "/" .. (name or "default")
        assert(profile.stub == stub, label .. " media backend")
        assert(profile.sync_only == (sync_only == true), label .. " async profile")
    end

    for _, plat in ipairs({"windows", "mingw", "macosx", "linux", "android"}) do
        check(plat, nil, {}, false)
        check(plat, nil, {stub = true}, true)
    end
    check("android", "Wear OS", {}, false)
    check("iphoneos", "iOS", {}, false)
    check("iphoneos", "iPadOS", {curl = true}, false)
    for _, plat in ipairs({"appletvos", "applexros"}) do
        check(plat, nil, {}, true)
        check(plat, nil, {ffmpeg = true}, false)
    end
    check("watchos", nil, {}, true)
    check("watchos", nil, {ffmpeg = true}, false)
    for _, name in ipairs({"HarmonyOS", "OpenHarmony", "HarmonyOS/OpenHarmony"}) do
        check("harmony", name, {ffmpeg = true}, true)
        check("harmony", name, {ffmpeg = true, curl = true}, false)
    end
    for _, name in ipairs({"FreeBSD", "NetBSD", "OpenBSD", "DragonFly BSD", "BSD"}) do
        check("bsd", name, {}, true)
        check("bsd", name, {ffmpeg = true}, false)
    end
    for _, name in ipairs({"Solaris", "AIX", "Haiku", "Cygwin"}) do
        check("cross", name, {ffmpeg = true, curl = true}, true)
    end
    for _, name in ipairs({"Emscripten", "WASI", "Generic", "unknown"}) do
        check("cross", name, {}, true, true)
    end
    check("wasm", nil, {}, true, true)
    check("wasm", nil, {tools = {"wasi"}}, true, true)
    print("AV platform selection checks passed")
end
