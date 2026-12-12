-- Resolve each storage engine independently using the target ABI, including standalone builds.
local managed = {
    windows = true, mingw = true, macosx = true, linux = true, android = true,
    iphoneos = true, watchos = true, appletvos = true, applexros = true, harmony = true
}

-- A host library can otherwise satisfy a link check when a cross compiler lacks its sysroot.
local abi = {
    windows = "defined(_WIN32) && !defined(__CYGWIN__)",
    linux = "defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__)",
    android = "defined(__ANDROID__)",
    harmony = "defined(__OHOS__)",
    macos = "TARGET_OS_OSX",
    ios = "TARGET_OS_IOS",
    watchos = "TARGET_OS_WATCH",
    tvos = "TARGET_OS_TV",
    visionos = "TARGET_OS_VISION",
    freebsd = "defined(__FreeBSD__)",
    netbsd = "defined(__NetBSD__)",
    openbsd = "defined(__OpenBSD__)",
    dragonfly = "defined(__DragonFly__)",
    bsd = "defined(__BSD__) || defined(__FreeBSD__) || defined(__NetBSD__) || " ..
          "defined(__OpenBSD__) || defined(__DragonFly__)",
    solaris = "defined(__sun) || defined(__sun__)",
    aix = "defined(_AIX)",
    haiku = "defined(__HAIKU__)",
    cygwin = "defined(__CYGWIN__)"
}

function xos_store_target(platform, plat, engine, stub)
    -- Wear OS uses the Android NDK and iPadOS uses the iPhoneOS SDK.
    local candidate = not stub and not platform.portable and abi[platform.system] ~= nil
    -- Xmake's SQLite package currently drops the visionOS simulator SDK when nesting Xmake.
    local use_package = managed[plat] and not (engine == "sqlite3" and platform.system == "visionos")
    -- Windows requires the UTF-8 path adapter in our patched LevelDB package.
    local can_probe = not (platform.windows and engine == "leveldb")
    local links = {}
    if platform.pthread then
        table.insert(links, "pthread")
    end
    if platform.system == "linux" or platform.system == "solaris" or
        platform.system == "android" or platform.system == "harmony" then
        table.insert(links, "dl")
    end
    if platform.posix and not platform.apple then
        table.insert(links, "m")
    end
    return {
        system = platform.system,
        abi = abi[platform.system],
        apple = platform.apple,
        managed = candidate and use_package or false,
        probe = candidate and not use_package and can_probe,
        links = links
    }
end

-- Check the target SDK by linking a tiny consumer. Never run target code on the build host.
function xos_store_check_sdk(build, name, source, libraries)
    local key = "store_has_" .. name
    local guard = (build.apple and "#include <TargetConditionals.h>\n" or "") ..
        "#if !(" .. build.abi .. ")\n#error Unexpected storage target ABI\n#endif\n"
    option(key)
        set_showmenu(false)
        set_languages("cxx20")
        add_links(table.unpack(libraries))
        if #build.links > 0 then
            add_syslinks(table.unpack(build.links))
        end
        on_check(function (option)
            import("lib.detect.check_cxxsnippets")
            option:enable(check_cxxsnippets(guard .. io.readfile(source), {target = option}))
        end)
    option_end()
    return has_config(key)
end
