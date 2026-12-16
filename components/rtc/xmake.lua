if os.projectdir() == os.scriptdir() then
    set_project("rtc")
end

if not XOS_RTC_TARGET.stub then
    includes("webrtc-package.lua")
end

target("rtc")
    set_kind("static")
    add_includedirs("../..", {public = true})
    add_headerfiles("(session.h)", "(audio-block.h)", "(options.h)", "(ice-server.h)", "(result.h)",
        "(state.h)", "(system-support.h)",
        {prefixdir = "components/rtc"})
    add_headerfiles("../../(common/types/result.h)", "../../(common/types/system-support.h)")

    if XOS_RTC_TARGET.stub then
        if XOS_RTC_TARGET.system == "wasi" then
            set_exceptions("no-cxx")
        end
        add_files("unsupported.cc")
        target_end()
        return
    end

    add_files("session.cc", "peer.cc", "negotiation.cc", "media.cc")
    -- Match WebRTC and Abseil layouts to the selected binary in every application build mode.
    if XOS_RTC_WEBRTC_M120 then
        -- The pinned OHOS archive was built with is_debug=true.
        add_defines("XOS_RTC_WEBRTC_M120", "DCHECK_ALWAYS_ON")
        add_forceincludes(path.join(os.scriptdir(), "native-api.h"))
    else
        add_defines("NDEBUG")
    end
    if is_plat("windows") then
        add_defines("WEBRTC_WIN", "NOMINMAX", "WIN32_LEAN_AND_MEAN", "WIN32",
            "_WIN32_WINNT=0x0A00", "UNICODE", "_UNICODE")
        add_syslinks("advapi32", "bcrypt", "crypt32", "d3d11", "dmoguids", "dwmapi", "iphlpapi",
            "msdmo", "ole32", "oleaut32", "secur32", "shcore", "strmiids", "winmm",
            "wmcodecdspuuid", "ws2_32",
            {public = true})
        set_runtimes("MT")
        add_defines("_ITERATOR_DEBUG_LEVEL=0", {public = true})
    elseif is_plat("macosx", "iphoneos") then
        add_defines("WEBRTC_POSIX", "WEBRTC_MAC")
        add_frameworks("AudioToolbox", "AVFoundation", "CoreAudio", "CoreFoundation",
            "CoreGraphics", "CoreMedia", "CoreVideo", "Foundation", "Metal", "MetalKit",
            "Network", "QuartzCore", "Security", "VideoToolbox", {public = true})
        if is_plat("iphoneos") then
            add_defines("WEBRTC_IOS")
            add_frameworks("GLKit", "OpenGLES", "UIKit", {public = true})
        else
            add_frameworks("AppKit", "IOKit", "IOSurface", "OpenGL", "ScreenCaptureKit",
                {public = true})
        end
    elseif is_plat("android") then
        add_defines("WEBRTC_POSIX", "WEBRTC_LINUX", "WEBRTC_ANDROID")
        add_syslinks("android", "dl", "EGL", "log", "OpenSLES", {public = true})
    elseif is_plat("linux") then
        add_defines("WEBRTC_POSIX", "WEBRTC_LINUX")
        add_syslinks("X11", "dl", "pthread", "rt", {public = true})
    elseif is_plat("harmony") then
        add_defines("WEBRTC_POSIX", "WEBRTC_OHOS")
        add_syslinks("hilog_ndk.z", "ohaudio", {public = true})
    end

    set_values("rtc.bundled_runtime", XOS_RTC_WEBRTC_BUNDLED_RUNTIME == true)
    if (get_config("rtc_webrtc_root") or "") == "" then
        add_packages("xos_rtc_webrtc")
    end

    on_load(function (target)
        import("core.project.config")
        local root = config.get("rtc_webrtc_root")
        if not root or root == "" then
            local sdk = target:pkg("xos_rtc_webrtc")
            root = sdk:installdir()
        end
        local include = path.join(root, "include")
        local libdir = path.join(root, "lib")
        if target:is_plat("android") and os.isdir(path.join(libdir, target:arch())) then
            libdir = path.join(libdir, target:arch())
        end

        if config.get("rtc_webrtc_root") and config.get("rtc_webrtc_root") ~= "" then
            local name = target:is_plat("windows") and "webrtc.lib" or "libwebrtc.a"
            assert(os.isfile(path.join(include, "api/peer_connection_interface.h")) and
                os.isfile(path.join(libdir, name)),
                "--rtc_webrtc_root must point to matching C++ headers and a native WebRTC archive")
        end
        target:add("sysincludedirs", include, path.join(include, "third_party/abseil-cpp"),
            path.join(include, "third_party/libyuv/include"))
        target:add("linkdirs", libdir, {public = true})
        target:add("links", "webrtc", {public = true})

        if target:values("rtc.bundled_runtime") or
            (target:is_plat("linux", "android") and os.isfile(path.join(root, "libcxx/__config_site"))) then
            target:add("includedirs", path.join(root, "libcxx"),
                path.join(include, "third_party/libc++abi/src/include"), {public = true})
            target:add("defines", "_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_EXTENSIVE",
                "_LIBCPP_INSTRUMENTED_WITH_ASAN=0", {public = true})
            target:add("cxxflags", "-nostdinc++", {public = true, force = true})
            target:add("ldflags", "-nostdlib++", {interface = true, force = true})
            target:add("shflags", "-nostdlib++", {interface = true, force = true})
        end
    end)
target_end()
