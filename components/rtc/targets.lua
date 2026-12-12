-- A prebuilt C++ archive must match the target ABI, including the Apple device family.
-- Wear OS uses Android's NDK and iPadOS uses the iPhoneOS SDK.
local archives = {
    windows = {x64 = "windows_x86_64", arm64 = "windows_arm64"},
    macosx = {arm64 = "macos_arm64"},
    linux = {x86_64 = "ubuntu-22.04_x86_64", arm64 = "ubuntu-22.04_armv8",
             aarch64 = "ubuntu-22.04_armv8"},
    android = {["arm64-v8a"] = "android", ["armeabi-v7a"] = "android"},
    iphoneos = {arm64 = "ios"},
    harmony = {["arm64-v8a"] = "ohos_arm64"}
}

function xos_rtc_target(plat, arch, appledev, custom, stub)
    local family = archives[plat]
    if stub or not family then
        return {stub = true}
    end
    local asset = family[arch]
    if (plat == "iphoneos" or plat == "macosx") and
        (appledev == "simulator" or appledev == "catalyst") then
        asset = nil
    end
    return {stub = not (custom or asset), asset = asset}
end
