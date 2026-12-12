-- Run with "xmake lua benchmark/rtc/platform-check.lua" from the repository root.
function main()
    local rtc = import("components.rtc.targets", {rootdir = os.curdir()})
    local function check(plat, arch, asset, appledev)
        local target = rtc.xos_rtc_target(plat, arch, appledev, false, false)
        local label = plat .. "/" .. arch .. "/" .. (appledev or "default")
        assert(target.stub == (asset == nil) and target.asset == asset, label)
        assert(rtc.xos_rtc_target(plat, arch, appledev, false, true).stub, label .. " forced stub")
    end

    check("windows", "x64", "windows_x86_64")
    check("windows", "arm64", "windows_arm64")
    check("macosx", "arm64", "macos_arm64")
    check("linux", "x86_64", "ubuntu-22.04_x86_64")
    check("linux", "aarch64", "ubuntu-22.04_armv8")
    check("linux", "arm64", "ubuntu-22.04_armv8")
    check("android", "armeabi-v7a", "android")
    check("android", "arm64-v8a", "android")
    check("iphoneos", "arm64", "ios")
    check("harmony", "arm64-v8a", "ohos_arm64")
    check("iphoneos", "arm64", nil, "simulator")
    check("macosx", "arm64", nil, "catalyst")
    check("macosx", "x86_64")
    check("windows", "x86")
    check("android", "x86_64")
    check("linux", "riscv64")
    check("harmony", "x86_64")
    for _, plat in ipairs({"watchos", "appletvos", "applexros", "bsd", "freebsd", "netbsd",
            "openbsd", "dragonfly", "solaris", "aix", "haiku", "cygwin", "msys", "mingw",
            "wasm", "emscripten", "wasi", "cross", "generic", "unknown"}) do
        check(plat, "arm64")
        check(plat, "x86_64")
    end
    assert(not rtc.xos_rtc_target("macosx", "x86_64", nil, true, false).stub)
    assert(rtc.xos_rtc_target("macosx", "arm64", nil, true, true).stub)
    print("RTC platform and architecture selection passed")
end
