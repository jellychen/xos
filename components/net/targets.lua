-- Select backends from the target ABI. An explicit cross toolchain needs its own curl.
local managed = {
    windows = true, mingw = true, macosx = true, linux = true, android = true, bsd = true
}
local apple_sdk = {
    macosx = true, iphoneos = true, watchos = true, appletvos = true, applexros = true
}
local capture = {
    windows = "windows", linux = "linux", android = "linux", harmony = "linux",
    macos = "bsd", freebsd = "bsd", netbsd = "bsd", openbsd = "bsd", dragonfly = "bsd", bsd = "bsd"
}

function xos_net_target(plat, platform, options)
    local system = platform.system
    local native = apple_sdk[plat] and (system == "watchos" or options.native or
        (system ~= "macos" and not options.curl)) or false
    local curl = system ~= "watchos" and not platform.portable and not native and
        (managed[plat] or options.curl) or false
    return {
        platform = platform,
        managed = managed[plat] or false,
        native = native,
        capture = curl and capture[system] or "unsupported",
        query_only = not (curl or native),
    }
end
