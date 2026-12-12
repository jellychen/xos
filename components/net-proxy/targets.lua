-- Keep the standalone build, installed SDK and source tests on the same target ABI.
function xos_net_proxy_target(plat, target_os, toolchains)
    local function normalize(name)
        return (name or ""):lower():gsub("[%s_/%-]", "")
    end
    local aliases = {
        mingw = "windows", macosx = "macos", wearos = "android",
        iphoneos = "ios", ipados = "ios", iphonesimulator = "ios",
        appletvos = "tvos", appletvsimulator = "tvos", watchsimulator = "watchos",
        applexros = "visionos", xros = "visionos", xrsimulator = "visionos",
        harmony = "ohos", harmonyos = "ohos", openharmony = "ohos", harmonyosopenharmony = "ohos",
        dragonflybsd = "dragonfly", sunos = "solaris", msys = "cygwin", wasm = "emscripten"
    }
    local bsd = {bsd = true, freebsd = true, netbsd = true, openbsd = true, dragonfly = true}
    local apple_flow = {macos = true, ios = true, tvos = true, visionos = true}
    local poll = {solaris = true, aix = true, haiku = true, cygwin = true, qnx = true}
    local name = normalize(plat)
    local requested = normalize(target_os)
    requested = aliases[requested] or requested
    if (name == "wasm" or name == "cross") and
        (requested == "wasi" or table.contains(table.wrap(toolchains), "wasi")) then
        name = "wasi"
    elseif name == "cross" or (name == "bsd" and bsd[requested]) then
        name = requested
    end
    name = aliases[name] or name
    local descriptor = apple_flow[name] or name == "watchos" or bsd[name] or poll[name] or
        name == "linux" or name == "android" or name == "ohos"
    if not descriptor and name ~= "windows" and name ~= "wasi" and name ~= "emscripten" then
        name = "generic"
    end
    return {
        system = name,
        descriptor = descriptor,
        apple_flow = apple_flow[name] or false,
        gsettings = name == "linux" or bsd[name] or false,
        poll = poll[name] or false,
        portable = not descriptor and name ~= "windows"
    }
end
