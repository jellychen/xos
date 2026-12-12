-- Run "xmake lua benchmark/net-p2p/platform-check.lua" from the repository root.
-- These checks exercise package and linker selection, without impersonating a target runtime.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local p2p = import("components.net-p2p.targets", {rootdir = os.curdir()})
    local function check(plat, name, system, mode, tools)
        local platform = common.xos_common_platform(plat, name, tools)
        local label = plat .. "/" .. (name or "default")
        assert(platform.system == system, label .. " resolved to " .. platform.system)
        local implicit = p2p.xos_net_p2p_target(plat, platform, true, false)
        local external = p2p.xos_net_p2p_target(plat, platform, true, true)
        local disabled = p2p.xos_net_p2p_target(plat, platform, false, true)
        assert(implicit.managed == (mode == "managed"), label .. " package")
        assert(implicit.native == implicit.managed, label .. " default backend")
        assert(not external.managed and external.native == (mode ~= "stub"), label .. " SDK")
        assert(not disabled.native and not disabled.managed and #disabled.links == 0, label .. " disabled")
        if mode == "stub" then
            assert(#external.links == 0 and not external.desktop, label .. " portable")
        else
            local function links(library)
                return table.contains(external.links, library) or false
            end
            assert(links("ws2_32") == (system == "windows"), label .. " Winsock")
            assert(links("pthread") == platform.pthread, label .. " threads")
            assert(links("socket") == (system == "solaris"), label .. " socket")
            assert(links("nsl") == (system == "solaris"), label .. " nsl")
            assert(links("network") == (system == "haiku"), label .. " network")
            assert(links("dl") == (system == "linux" or system == "android" or
                system == "harmony" or system == "solaris"), label .. " dl")
        end
    end

    for _, row in ipairs({
        {"Windows", "windows", "windows"}, {"Windows", "windows", "mingw"},
        {"macOS", "macos", "macosx"}, {"Linux", "linux", "linux"},
        {"Android", "android", "android"}, {"Wear OS", "android", "android"},
        {"iOS", "ios", "iphoneos"}, {"iPadOS", "ios", "iphoneos"},
        {"watchOS", "watchos", "watchos", "sdk"}, {"tvOS", "tvos", "appletvos", "sdk"},
        {"visionOS", "visionos", "applexros", "sdk"},
        {"HarmonyOS/OpenHarmony", "harmony", "harmony"}, {"OpenHarmony", "harmony", "harmony"},
        {"HarmonyOS", "harmony", "harmony"}, {"FreeBSD", "freebsd", "bsd"},
        {"NetBSD", "netbsd", "bsd"}, {"OpenBSD", "openbsd", "bsd"},
        {"DragonFly BSD", "dragonfly", "bsd"}, {"BSD", "bsd", "bsd"},
        {"Solaris", "solaris", "solaris", "sdk"}, {"Haiku", "haiku", "haiku", "sdk"},
        {"Cygwin", "cygwin", "cygwin", "sdk"}, {"AIX", "aix", "aix", "sdk"}
    }) do
        check(row[3], row[1], row[2], row[4] or "managed")
        check("cross", row[1], row[2], "sdk")
    end
    check("wasm", nil, "emscripten", "stub")
    check("wasm", nil, "wasi", "stub", {"wasi"})
    check("cross", nil, "wasi", "stub", "wasi")
    check("cross", "WASI", "wasi", "stub")
    check("cross", "Emscripten", "emscripten", "stub")
    check("cross", "Generic", "generic", "stub")
    check("cross", "unknown", "generic", "stub")
    print("Net P2P platform selection checks passed")
end
