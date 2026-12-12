-- Normalize Xmake's native platform names and explicit cross targets in one place.
-- Select the backend from the target ABI even when running Xmake on another OS.
local aliases = {
    mingw = "windows", macosx = "macos", wearos = "android",
    iphoneos = "ios", ipados = "ios", appletvos = "tvos", applexros = "visionos",
    harmonyos = "harmony", openharmony = "harmony", harmonyosopenharmony = "harmony",
    ohos = "harmony", dragonflybsd = "dragonfly", sunos = "solaris", msys = "cygwin"
}
local apple = {macos = true, ios = true, watchos = true, tvos = true, visionos = true}
local bsd = {bsd = true, freebsd = true, netbsd = true, openbsd = true, dragonfly = true}
local unix = {solaris = true, aix = true, haiku = true, cygwin = true}

function xos_common_platform(plat, target_os, toolchains)
    local name = (target_os or ""):lower():gsub("[%s_/%-]", "")
    local system = aliases[plat] or plat
    if (plat == "cross" or plat == "wasm") and
        (name == "wasi" or table.contains(table.wrap(toolchains), "wasi")) then
        system = "wasi"
    elseif plat == "wasm" then
        system = "emscripten"
    elseif plat == "cross" or (plat == "bsd" and bsd[aliases[name] or name]) then
        system = aliases[name] or name
    end

    local linux = system == "linux" or system == "android"
    local posix = linux or system == "harmony" or apple[system] or bsd[system] or unix[system]
    local windows = system == "windows"
    if not posix and not windows and system ~= "wasi" and system ~= "emscripten" then
        system = "generic"
    end
    return {
        system = system,
        windows = windows,
        apple = apple[system] or false,
        posix = posix or false,
        -- Apple mobile platforms provide a run loop but prohibit launching children.
        launch = posix and (not apple[system] or system == "macos") or false,
        epoll = linux,
        pthread = system == "linux" or bsd[system] or system == "solaris" or system == "aix",
        portable = not posix and not windows
    }
end

-- Common and the standalone Timer must agree with callers on inline exception handling.
function xos_common_portable_runtime(system)
    add_defines("COMMON_PORTABLE", {public = true})
    if system == "wasi" then
        add_cxxflags("-fno-exceptions", {force = true, public = true})
    elseif system == "emscripten" then
        add_cxxflags("-fexceptions", {force = true, public = true})
        add_ldflags("-fexceptions", {force = true, public = true})
    end
end
