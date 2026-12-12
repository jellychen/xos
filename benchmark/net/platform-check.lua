-- Run "xmake lua benchmark/net/platform-check.lua" without installing any target SDK.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local net = import("components.net.targets", {rootdir = os.curdir()})
    local function check(plat, name, options, expected, capture)
        local platform = common.xos_common_platform(plat, name, options.tools)
        local target = net.xos_net_target(plat, platform, options)
        local actual = target.query_only and "unsupported" or target.native and "urlsession"
            or options.curl and "external" or "managed"
        local label = plat .. "/" .. (name or "default")
        assert(actual == expected, label .. " selected " .. actual .. ", expected " .. expected)
        assert(target.capture == (capture or "unsupported"), label .. " capture backend")
        assert(not target.query_only or not target.managed, label .. " unexpected package dependency")
    end

    for _, plat in ipairs({"windows", "mingw"}) do
        check(plat, "Windows", {}, "managed", "windows")
    end
    check("macosx", "macOS", {}, "managed", "bsd")
    check("macosx", "macOS", {native = true}, "urlsession")
    check("linux", "Linux", {}, "managed", "linux")
    for _, name in ipairs({"Android", "Wear OS"}) do
        check("android", name, {}, "managed", "linux")
    end
    for name, plat in pairs({iOS = "iphoneos", iPadOS = "iphoneos", tvOS = "appletvos",
                             visionOS = "applexros"}) do
        check(plat, name, {}, "urlsession")
        check(plat, name, {curl = true}, "external")
    end
    check("watchos", "watchOS", {}, "urlsession")
    check("watchos", "watchOS", {curl = true}, "urlsession")
    for _, name in ipairs({"HarmonyOS", "OpenHarmony", "HarmonyOS/OpenHarmony"}) do
        check("harmony", name, {}, "unsupported")
        check("harmony", name, {curl = true}, "external", "linux")
        check("cross", name, {curl = true}, "external", "linux")
    end
    for _, name in ipairs({"FreeBSD", "NetBSD", "OpenBSD", "DragonFly BSD", "BSD"}) do
        check("bsd", name, {}, "managed", "bsd")
        check("cross", name, {curl = true}, "external", "bsd")
    end
    for _, name in ipairs({"Solaris", "AIX", "Haiku", "Cygwin"}) do
        check("cross", name, {}, "unsupported")
        check("cross", name, {curl = true}, "external")
    end
    for _, name in ipairs({"Emscripten", "WASI", "Generic", "unknown"}) do
        check("cross", name, {}, "unsupported")
        check("cross", name, {curl = true}, "unsupported")
    end
    check("wasm", nil, {}, "unsupported")
    check("wasm", nil, {tools = {"wasi"}, curl = true}, "unsupported")
    print("Net platform selection checks passed")
end
