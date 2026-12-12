-- Validate the backend policy independently of installed target SDKs.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local crypto = import("components.crypto.targets", {rootdir = os.curdir()})
    local function resolve(plat, osname, backend, sdk, toolchain)
        local platform = common.xos_common_platform(plat, osname, toolchain)
        return crypto.xos_crypto_target(platform, backend or "auto", sdk or false, plat == "cross")
    end

    local native = {
        "Windows", "macOS", "Linux", "Android", "Wear OS", "iOS", "iPadOS", "watchOS", "tvOS",
        "visionOS", "HarmonyOS/OpenHarmony", "FreeBSD", "NetBSD", "OpenBSD", "DragonFly BSD",
        "BSD", "Solaris", "AIX", "Haiku", "Cygwin", "HarmonyOS", "OpenHarmony", "OHOS", "SunOS"
    }
    for _, name in ipairs(native) do
        local build = resolve("cross", name)
        assert(build.probe and not build.package, name .. " must check the target SDK")
        assert(resolve("cross", name, "openssl", true).probe, name .. " ignored an explicit SDK")
        local forced = resolve("cross", name, "unsupported", true)
        assert(not forced.probe and not forced.package, name .. " ignored the forced fallback")
    end

    for _, name in ipairs({"Emscripten", "WASI", "Generic", "unknown", ""}) do
        local build = resolve("cross", name, "auto", true)
        assert(not build.probe and not build.package, name .. " tried to use a host library")
    end
    assert(resolve("wasm", "linux").system == "emscripten")
    assert(resolve("cross", "linux", nil, false, {"wasi"}).system == "wasi")
    assert(resolve("wasm", "", nil, true, "wasi").system == "wasi")
    assert(resolve("bsd", "DragonFly BSD").system == "dragonfly")
    for _, plat in ipairs({"windows", "mingw", "macosx", "linux", "android", "iphoneos"}) do
        assert(resolve(plat).package, plat .. " lost its OpenSSL package")
        assert(resolve(plat, nil, nil, true).probe, plat .. " ignored the provided SDK")
        assert(not resolve(plat, nil, "unsupported").package, plat .. " requested a disabled package")
    end
    print("Crypto target policy passed")
end
