-- Map Common's target names to case-sensitive upstream build systems.
local systems = {
    windows = "Windows", macos = "Darwin", linux = "Linux", android = "Android",
    ios = "iOS", watchos = "watchOS", tvos = "tvOS", visionos = "visionOS", harmony = "OHOS",
    bsd = "BSD", freebsd = "FreeBSD", netbsd = "NetBSD", openbsd = "OpenBSD",
    dragonfly = "DragonFly", solaris = "SunOS", aix = "AIX", haiku = "Haiku", cygwin = "CYGWIN",
    emscripten = "Emscripten", wasi = "WASI", generic = "Generic"
}

function xos_mimalloc_platform(plat, target_os, mode)
    local system = systems[target_os] or "Generic"
    local elf = system == "Linux" or system:endswith("BSD") or system == "DragonFly"
    local wasm = system == "WASI" or system == "Emscripten"
    -- The redirect DLL and dyld interposition require the native Xmake platform setup.
    local dynamic = plat == "windows" or plat == "macosx"
    local override = mode ~= "off" and (elf or wasm or dynamic)
    return {
        system = system,
        elf = elf,
        wasm = wasm,
        override = override,
        shared = override and dynamic
    }
end
