-- Distribute one release per target to keep the binary and C++ headers in sync.
local distribution = "m138.7204.0.5"
local downloads = {
    macos_arm64 = "91acd7e4655e9abc3165e3e2cbbe61f30b78c91a157bf5872092cc1033231888",
    ios = "644b90b66089896cf6e6cea89e36fe7898f8b1bdd15562604f37e78c4be0fe62",
    android = "b8136288e7ab9b1f21fd1769d6154c5709027b363d4a29f57d45ee4ee1ae2f49",
    ["ubuntu-22.04_x86_64"] = "d54b31d315f34a13dcb0d2a8334df13f582ffc0cd1c23844b7fbadbcd3106f96",
    ["ubuntu-22.04_armv8"] = "67ff7e59121fd8d5adb20fd22af45910bab6283973f73f140f0fdcff5fc4721e",
    windows_arm64 = "954b390dcc43b60f1243d75cdac4127f145fcad53653ff0b1c52cc05d921fc83",
    windows_x86_64 = "1a2367448be38cf99f16b9a30ba93d3cc0f59022aa26252ef117d46a09eacd66"
}

local harmony_commit = "762168516c67a546955263c04d66014258992c8d"
local harmony_headers = "2fab53a3a51b56c77e4a2fd0fded45ac2e3e9be3063551443eb9487d351f4f3d"
local harmony_library = "15db40eceb9c55174d9ad38b2e88607748636d698ca1bfb570fc717921cd90e2"
local asset = XOS_RTC_TARGET.asset
local root = get_config("rtc_webrtc_root") or ""
local url = get_config("rtc_webrtc_url") or ""
local sha256 = get_config("rtc_webrtc_sha256") or ""
local harmony_sdk = asset == "ohos_arm64" and root == "" and url == ""
local bundled_runtime = asset and (is_plat("linux") or is_plat("android")) and
    root == "" and (url == "" or sha256 == downloads[asset])

if root ~= "" and url ~= "" then
    raise("Choose one of --rtc_webrtc_root and --rtc_webrtc_url")
end
if url ~= "" and (#sha256 ~= 64 or not sha256:match("^%x+$")) then
    raise("--rtc_webrtc_url requires --rtc_webrtc_sha256 with a 64-digit SHA-256")
end
if harmony_sdk then
    url = "https://codeload.github.com/hezhubo/OhosWebrtc/tar.gz/" .. harmony_commit ..
        "#OhosWebrtc-" .. harmony_commit .. ".tar.gz"
    sha256 = harmony_headers
elseif url == "" and root == "" then
    local extension = is_plat("windows") and ".zip" or ".tar.gz"
    url = "https://github.com/shiguredo-webrtc-build/webrtc-build/releases/download/" ..
        distribution .. "/webrtc." .. asset .. extension
    sha256 = downloads[asset]
end

-- Keep each external archive in its own cache entry, including packages supplied by the user.
local version = (harmony_sdk and "120.0.0" or "138.7204.5") .. "+" .. sha256
if root == "" then
    package("xos_rtc_webrtc")
        set_kind("library")
        set_homepage("https://webrtc.googlesource.com/src/")
        set_description("Native Chromium WebRTC SDK")
        add_urls(url)
        add_versions(version, sha256)
        if harmony_sdk then
            add_resources(version, "ohos_webrtc",
                "https://media.githubusercontent.com/media/hezhubo/OhosWebrtc/" ..
                harmony_commit .. "/out/arm64-v8a/libwebrtc.a", harmony_library)
        end
        if bundled_runtime then
            -- Release archives omit extensionless libc++ headers. Use the DEPS revisions.
            add_resources(version, "libcxx",
                "https://chromium.googlesource.com/external/github.com/llvm/llvm-project/libcxx.git/" ..
                "+archive/a01c02c9d4acbdae3b7e8a2f3ee58579a9c29f96/include.tar.gz",
                "33c1aa66c0ae1d20b9ad8c160a9dffe347707dcb3b8e2dd3274fd1a3f904cba0")
            add_resources(version, "buildtools",
                "https://chromium.googlesource.com/chromium/src/buildtools.git/" ..
                "+archive/1fc7350e65e9d7848c083b83aaf67611e74a5654/third_party/libc++.tar.gz",
                "30d9eda746782dc090f62b7b1de5760ba0eb2d7ec3d1a14aa257897d8daba6e7")
        end
        on_install(function (package)
            -- xmake can collapse the single archive root when extracting the package.
            local source = os.isdir("include") and os.curdir() or path.join(os.curdir(), "webrtc")
            local harmony_archive = package:resourcefile("ohos_webrtc")
            if harmony_archive then
                source = path.absolute("ohos_webrtc/src/main/cpp/deps/webrtc")
            end
            assert(os.isfile(path.join(source, "include/api/peer_connection_interface.h")),
                "Expected a native WebRTC SDK with include/api and lib directories")
            local lib = package:is_plat("windows") and "webrtc.lib" or "libwebrtc.a"
            local archive = harmony_archive or path.join(source, "lib", lib)
            if package:is_plat("android") and not os.isfile(archive) then
                archive = path.join(source, "lib", package:arch(), lib)
            end
            assert(os.isfile(archive), "SDK is missing the target archive " .. archive)
            os.cp(path.join(source, "include"), package:installdir())
            os.cp(archive, package:installdir("lib"))
            local libcxx = package:resourcedir("libcxx")
            if libcxx then
                local headers = package:installdir("libcxx")
                local config = package:resourcedir("buildtools")
                os.cp(path.join(libcxx, "*"), headers)
                os.cp(path.join(config, "__config_site"), headers)
                if os.isfile(path.join(config, "__assertion_handler")) then
                    os.cp(path.join(config, "__assertion_handler"), headers)
                end
                assert(os.isfile(path.join(headers, "span")),
                    "Missing the Chromium libc++ standard headers")
            end
            if os.isfile(path.join(source, "NOTICE")) then
                os.cp(path.join(source, "NOTICE"), package:installdir())
            end
        end)
    package_end()
    add_requires("xos_rtc_webrtc " .. version, {system = false})
end

-- Use an explicit build option to support prebuilt WebRTC with the platform's normal runtime.
XOS_RTC_WEBRTC_BUNDLED_RUNTIME = bundled_runtime
XOS_RTC_WEBRTC_M120 = harmony_sdk
