-- Profiles are immutable. Targets sharing a profile still report their original OS name.
local profiles = {}

profiles.aix = {x11 = true, pthread = true}
profiles.solaris = profiles.aix

profiles.android = {
    window = "android/android-window-surface",
    feature = "ANDROID_WINDOW",
    libraries = {"android"}
}
profiles.wearos = profiles.android

profiles.bsd = {x11 = true, wayland = true, pthread = true}
profiles.dragonfly = profiles.bsd
profiles.freebsd = profiles.bsd
profiles.openbsd = profiles.bsd

profiles.emscripten = {
    window = "emscripten/web-canvas-surface",
    feature = "WEB_CANVAS",
    wasm = true
}

profiles.generic = {}

profiles.haiku = {
    window = "haiku/haiku-window-surface",
    feature = "HAIKU",
    libraries = {"be"},
    desktop = true
}

profiles.harmonyos = {
    window = "harmony/harmony-window-surface",
    feature = "HARMONY_WINDOW",
    libraries = {"native_window", "native_buffer"}
}
profiles.openharmony = profiles.harmonyos

profiles.ios = {
    window = "ios/uikit-window-surface",
    feature = "UIKIT",
    frameworks = {"UIKit", "QuartzCore"},
    apple = true,
    accelerate = true
}
profiles.ipados = profiles.ios

-- Linux and NetBSD use librt for the optional Wayland shared-memory path.
profiles.linux = {x11 = true, wayland = true, shm_rt = true, pthread = true}
profiles.netbsd = profiles.linux

profiles.macos = {
    window = "macos/appkit-window-surface",
    feature = "APPKIT",
    frameworks = {"AppKit", "QuartzCore"},
    apple = true,
    desktop = true,
    accelerate = true
}

-- tvOS and visionOS use UIKit without the mobile matrix blur kernel.
profiles.tvos = table.clone(profiles.ios)
profiles.tvos.accelerate = false
profiles.visionos = profiles.tvos

profiles.wasi = {wasm = true, wasi = true}

profiles.watchos = {
    window = "watchos/watchkit-window-surface",
    feature = "WATCHKIT",
    frameworks = {"WatchKit", "UIKit", "Foundation"},
    apple = true
}

profiles.windows = {
    window = "windows/win32-window-surface",
    feature = "WIN32",
    libraries = {"gdi32", "user32"},
    desktop = true
}

-- Cygwin/X is opt-in alongside the Win32 adapter.
profiles.cygwin = table.clone(profiles.windows)
profiles.cygwin.x11 = false

XOS_PICASSO_PROFILES = profiles
