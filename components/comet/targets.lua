-- Use the target ABI for both the SDK link check and the final library.
local managed = {
    windows = true, mingw = true, macosx = true, linux = true,
    android = true, iphoneos = true, appletvos = true, applexros = true
}

local links = {
    windows = {"ws2_32", "iphlpapi", "userenv", "psapi", "advapi32", "dbghelp", "ole32",
               "shell32", "user32", "uuid"},
    linux = {"pthread", "dl", "rt", "m"},
    android = {"dl"},
    harmony = {"dl"},
    netbsd = {"pthread", "m", "kvm"},
    solaris = {"pthread", "kstat", "nsl", "sendfile", "socket", "rt"},
    aix = {"pthread", "perfstat"},
    haiku = {"bsd", "network"},
    cygwin = {"pthread"}
}

function xos_comet_target(normalize, plat, target_os, toolchains, stub, android_api)
    local name = (target_os or ""):lower():gsub("[%s_/%-]", "")
    local platform = normalize(plat == "xros" and "applexros" or plat,
        name == "xros" and "visionos" or name, toolchains)
    local system = platform.system
    -- watchOS cannot provide Comet's unrestricted TCP listener and UDP transport.
    local candidate = not stub and not platform.portable and system ~= "watchos"
    -- The managed libuv recipe requires Android API 24 or newer.
    local api = tonumber(android_api)
    local use_packages = managed[plat] and not (system == "android" and api and api < 24)
    return {
        system = system,
        candidate = candidate,
        managed = candidate and use_packages or false,
        links = links[system] or (platform.pthread and {"pthread", "m"} or {})
    }
end
