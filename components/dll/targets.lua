-- Resolve the target OS once for the loader, XCOM, and installed SDK consumers.
local platform = get_config("plat") or os.host()
if is_plat("cross") then
    platform = get_config("target_os") or "generic"
end
if is_plat("wasm", "cross") and (get_config("target_os") == "wasi" or
        table.contains(table.wrap(get_config("toolchain")), "wasi")) then
    platform = "wasi"
end

platform = platform:lower()
local aliases = {
    mingw = "windows", msys = "cygwin", macosx = "macos", iphoneos = "ios", ipados = "ios",
    appletvos = "tvos", applexros = "visionos", xros = "visionos", wearos = "android",
    iphonesimulator = "ios", appletvsimulator = "tvos", watchsimulator = "watchos",
    xrsimulator = "visionos",
    harmony = "ohos", harmonyos = "ohos", openharmony = "ohos", ["harmonyos/openharmony"] = "ohos",
    wasm = "emscripten", sunos = "solaris", ["wear os"] = "android", ["wear-os"] = "android",
    dragonflybsd = "dragonfly", ["dragonfly bsd"] = "dragonfly", ["dragonfly-bsd"] = "dragonfly"
}
platform = aliases[platform] or platform
local function matches(...)
    return table.contains({...}, platform)
end

local apple_mobile = matches("ios", "watchos", "tvos", "visionos")
local bsd = matches("bsd", "freebsd", "netbsd", "openbsd", "dragonfly")
local mobile = matches("android", "ohos")
local desktop = matches("windows", "macos", "linux", "solaris", "aix", "haiku", "cygwin") or bsd
XOS_DLL_TARGET = {
    name = platform,
    apple = apple_mobile or platform == "macos",
    mobile = mobile,
    native = desktop or mobile or apple_mobile,
    tools = desktop and not is_plat("cross"),
    link_dl = mobile or matches("linux", "solaris", "aix"),
    pthread = bsd or matches("linux", "solaris", "aix"),
    wasm = matches("emscripten", "wasi"),
    static_plugin = apple_mobile or not (desktop or mobile)
}
