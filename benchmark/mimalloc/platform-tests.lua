-- Exercise the same target selection used by the package and its consumers without an SDK.
function main()
    local common = import("common.platform", {rootdir = os.curdir()})
    local module = import("common.mimalloc.targets", {rootdir = os.curdir()})
    local function resolve(plat, target, tools, mode)
        local platform = common.xos_common_platform(plat, target, tools)
        return module.xos_mimalloc_platform(plat, platform.system, mode)
    end
    local cases = {
        -- Xmake platform, optional target OS, upstream system, expected link behavior.
        {"windows", "", "Windows", "shared"},
        {"macosx", "", "Darwin", "shared"},
        {"linux", "", "Linux", "elf"},
        {"android", "", "Android"},
        {"cross", "Wear OS", "Android"},
        {"iphoneos", "", "iOS"},
        {"cross", "ipados", "iOS"},
        {"watchos", "", "watchOS"},
        {"appletvos", "", "tvOS"},
        {"applexros", "", "visionOS"},
        {"harmony", "", "OHOS"},
        {"cross", "harmonyos", "OHOS"},
        {"cross", "openharmony", "OHOS"},
        {"cross", "HarmonyOS/OpenHarmony", "OHOS"},
        {"cross", "ohos", "OHOS"},
        {"bsd", "", "BSD", "elf"},
        {"bsd", "FreeBSD", "FreeBSD", "elf"},
        {"cross", "freebsd", "FreeBSD", "elf"},
        {"cross", "netbsd", "NetBSD", "elf"},
        {"cross", "openbsd", "OpenBSD", "elf"},
        {"cross", "DragonFly BSD", "DragonFly", "elf"},
        {"cross", "dragonfly", "DragonFly", "elf"},
        {"cross", "bsd", "BSD", "elf"},
        {"solaris", "", "SunOS"},
        {"cross", "sunos", "SunOS"},
        {"cross", "aix", "AIX"},
        {"haiku", "", "Haiku"},
        {"cygwin", "", "CYGWIN"},
        {"msys", "", "CYGWIN"},
        {"mingw", "", "Windows"},
        {"wasm", "", "Emscripten", "wasm"},
        {"cross", "emscripten", "Emscripten", "wasm"},
        {"cross", "wasi", "WASI", "wasm"},
        {"wasm", "wasi", "WASI", "wasm"},
        {"cross", "generic", "Generic"},
        {"cross", "unknown", "Generic"},
        -- A target OS hint for a cross toolchain must not turn a mobile build into ELF override.
        {"android", "linux", "Android"},
        {"harmony", "linux", "OHOS"}
    }
    for _, case in ipairs(cases) do
        local plat, target, system, method = table.unpack(case)
        local name = plat .. "/" .. target
        local result = resolve(plat, target, nil, "auto")
        assert(result.system == system, name .. " selected " .. result.system)
        assert(result.override == (method ~= nil), name .. " chose the wrong override mode")
        assert(result.shared == (method == "shared"), name .. " chose the wrong library kind")
        assert(result.elf == (method == "elf"), name .. " chose the wrong ELF link flags")
        assert(result.wasm == (method == "wasm"), name .. " chose the wrong test runner")
        local explicit = resolve(plat, target, nil, "off")
        assert(not explicit.override and not explicit.shared, name .. " ignored explicit mode")
    end
    assert(resolve("cross", "", {"wasi"}).system == "WASI")
    assert(resolve("wasm", "", "wasi").system == "WASI")
    print("Verified %d mimalloc target configurations", #cases + 2)
end
