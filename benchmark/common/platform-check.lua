-- Run with "xmake lua benchmark/common/platform-check.lua" from the repository root.
-- Exercise the same selector used for target sources, test sources and system libraries.
function main()
    local selector = import("common.platform", {rootdir = os.projectdir()})
    local function check(plat, name, expected, group, tools)
        local target = selector.xos_common_platform(plat, name, tools)
        local label = plat .. "/" .. (name or "default")
        assert(target.system == expected, label .. " resolved to " .. target.system)
        assert(target.portable == (group == "portable"), label .. " portable profile")
        assert(target.windows == (group == "windows"), label .. " Windows dispatcher")
        assert(target.apple == (group == "mobile" or group == "mac"), label .. " Apple dispatcher")
        assert(target.posix == (group ~= "portable" and group ~= "windows"), label .. " POSIX loop")
        assert(target.launch == (group == "unix" or group == "mac"), label .. " POSIX launch")
        assert(target.epoll == (expected == "android" or expected == "linux"), label .. " epoll")
    end

    local targets = {
        {"Windows", "windows", "windows"}, {"macOS", "macos", "mac"},
        {"Linux", "linux", "unix"}, {"Android", "android", "unix"}, {"Wear OS", "android", "unix"},
        {"iOS", "ios", "mobile"}, {"iPadOS", "ios", "mobile"}, {"watchOS", "watchos", "mobile"},
        {"tvOS", "tvos", "mobile"}, {"visionOS", "visionos", "mobile"},
        {"HarmonyOS/OpenHarmony", "harmony", "unix"}, {"HarmonyOS", "harmony", "unix"},
        {"OpenHarmony", "harmony", "unix"}, {"FreeBSD", "freebsd", "unix"},
        {"NetBSD", "netbsd", "unix"}, {"OpenBSD", "openbsd", "unix"},
        {"DragonFly BSD", "dragonfly", "unix"}, {"BSD", "bsd", "unix"},
        {"Solaris", "solaris", "unix"}, {"AIX", "aix", "unix"}, {"Haiku", "haiku", "unix"},
        {"Cygwin", "cygwin", "unix"}, {"Emscripten", "emscripten", "portable"},
        {"WASI", "wasi", "portable"}, {"Generic", "generic", "portable"}
    }
    for _, target in ipairs(targets) do
        check("cross", target[1], target[2], target[3])
        check(target[2], nil, target[2], target[3])
    end
    check("wasm", nil, "emscripten", "portable")
    check("wasm", nil, "wasi", "portable", {"wasi"})
    check("cross", "", "wasi", "portable", "wasi")
    check("cross", "unknown", "generic", "portable")
    check("bsd", "dragonfly-bsd", "dragonfly", "unix")
    check("mingw", nil, "windows", "windows")
    check("macosx", "linux", "macos", "mac")
    check("iphoneos", nil, "ios", "mobile")
    check("appletvos", nil, "tvos", "mobile")
    check("applexros", nil, "visionos", "mobile")
    print("Common platform selection checks passed")
end
