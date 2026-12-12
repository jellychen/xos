-- Resolve the target ABI before selecting packages or requiring Common's worker pool.
local desktop = {windows = true, mingw = true, macosx = true, linux = true}

function xos_zlib_target(plat, platform, options)
    local portable = platform.system == "wasi" or platform.system == "generic"
    local enabled = not portable and not options.stub
    local managed = enabled and desktop[plat] and options.root == "" or false
    local workers = options.workers == true or (options.workers ~= false and desktop[plat])
    return {
        platform = platform,
        root = options.root,
        portable = portable,
        managed = managed,
        probe = enabled and not managed,
        workers = enabled and workers and options.common and not platform.portable or false,
        zlib_link = platform.windows and plat ~= "mingw" and "zlib" or "z"
    }
end
