-- Keep SDK selection independent of the host running Xmake. Only native toolchains
-- with a matching Audio, Net and FFmpeg configuration can enable the real backend.
local managed = {
    macosx = true, windows = true, mingw = true, linux = true, android = true, iphoneos = true
}
local external = {
    watchos = true, appletvos = true, applexros = true, harmony = true, bsd = true
}

function xos_av_target(plat, net, options)
    local codecs = managed[plat] or (external[plat] and options.ffmpeg)
    return {
        stub = options.stub or net.query_only or not codecs,
        sync_only = net.platform.portable
    }
end
