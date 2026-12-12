-- Verify the target selector without requiring every SDK on the build machine.
function main()
    local targets = import("components.net-proxy.targets", {rootdir = os.projectdir()})
    local resolve = targets.xos_net_proxy_target
    local count = 0
    local function check(names, system, backend)
        for _, name in ipairs(names) do
            for _, target in ipairs({resolve(name), resolve("cross", name)}) do
                assert(target.system == system, "wrong system for " .. name)
                assert(target.portable == (backend == "portable"), "wrong fallback for " .. name)
                assert(target.descriptor == (backend ~= "portable" and backend ~= "windows"),
                    "wrong descriptor support for " .. name)
                assert(target.apple_flow == (backend == "flow"), "wrong packet flow for " .. name)
                assert(target.gsettings == (backend == "gnome"), "wrong proxy for " .. name)
                assert(target.poll == (backend == "poll"), "wrong poll backend for " .. name)
                count = count + 1
            end
        end
    end
    check({"Windows", "mingw"}, "windows", "windows")
    check({"macOS", "macosx"}, "macos", "flow")
    check({"Linux"}, "linux", "gnome")
    check({"Android", "Wear OS", "wear_os"}, "android", "host")
    check({"iOS", "iPadOS", "iphoneos", "iphonesimulator"}, "ios", "flow")
    check({"watchOS", "watchsimulator"}, "watchos", "host")
    check({"tvOS", "appletvos", "appletvsimulator"}, "tvos", "flow")
    check({"visionOS", "applexros", "xros", "xrsimulator"}, "visionos", "flow")
    check({"HarmonyOS/OpenHarmony", "HarmonyOS", "OpenHarmony", "ohos", "harmony"}, "ohos", "host")
    check({"FreeBSD"}, "freebsd", "gnome")
    check({"NetBSD"}, "netbsd", "gnome")
    check({"OpenBSD"}, "openbsd", "gnome")
    check({"DragonFly BSD", "dragonfly"}, "dragonfly", "gnome")
    check({"BSD"}, "bsd", "gnome")
    check({"Solaris", "sunos"}, "solaris", "poll")
    check({"AIX"}, "aix", "poll")
    check({"Haiku"}, "haiku", "poll")
    check({"Cygwin", "msys"}, "cygwin", "poll")
    check({"Emscripten", "wasm"}, "emscripten", "portable")
    check({"WASI"}, "wasi", "portable")
    check({"Generic", "unknown"}, "generic", "portable")
    assert(resolve("bsd", "DragonFly BSD").system == "dragonfly")
    assert(resolve("wasm", "WASI").system == "wasi")
    assert(resolve("cross", nil, {"wasi"}).system == "wasi")
    assert(resolve("wasm", nil, "wasi").system == "wasi")
    assert(resolve("cross").system == "generic")
    print("net-proxy target selection passed for %d native and cross cases", count + 5)
end
