-- Only request managed packages for toolchains with a matching FFmpeg recipe.
local managed = {
    macosx = true, windows = true, mingw = true, linux = true, android = true, iphoneos = true
}
local native = {
    macosx = true, iphoneos = true, appletvos = true, applexros = true, watchos = true,
    android = true, harmony = true, windows = true, mingw = true, linux = true, bsd = true
}

function xos_capture_target(plat, platform, options)
    local system = platform.system
    -- Native mobile backends need their platform SDK, but can deliver raw frames
    -- and audio without a file encoder. Cross Unix builds opt in with a target SDK.
    local desktop = platform.windows or (platform.posix and not platform.apple and
        system ~= "android" and system ~= "harmony")
    local codecs = options.use_ffmpeg ~= false and options.common and (managed[plat] or options.ffmpeg)
    local stub = options.stub or not (native[plat] or (desktop and codecs))
    return {
        system = system,
        stub = stub,
        desktop = not stub and desktop,
        apple = not stub and platform.apple,
        encoding = not stub and system ~= "watchos" and codecs
    }
end
