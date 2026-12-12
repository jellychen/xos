"""Check portable Nerion queries using Clang target macros, without linking graphics SDKs.

The target compiler checks each translation unit. The host executes only the preprocessed
integer/enum logic, which has no system headers, system calls or ABI-specific data.
These tests do not establish that a graphics driver supports presentation on a device.
"""

import argparse
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "components/nerion/system-support.cc"
TRACE = ROOT / "components/nerion/tracer/trace-support.cc"
TEST = ROOT / "benchmark/tests/nerion-support.cc"

# API bits are ordered as in the independent SDK consumer, Metal, GLES, Vulkan, D3D12.
# Native masks cover CAMetalLayer, CAEAGLLayer, HWND, X11, Wayland, Android and OHOS.
NONE = (0, 0, 0, 0, 0, 0, 0)
PROFILES = {
    "unsupported": ("", 0, 0, 0, 0, NONE),
    "windows": ("HAS_GLES HAS_VULKAN HAS_D3D12 HAS_DESKTOP_WINDOW UI_HOST_D3D12 "
                "HAS_SKIA HAS_D3D12_SKIA", 14, 14, 8, 14, (0, 0, 14, 0, 0, 0, 0)),
    "mac": ("HAS_APPLE_LAYER HAS_METAL HAS_GLES HAS_VULKAN HAS_DESKTOP_WINDOW "
            "UI_HOST_METAL HAS_SKIA", 7, 7, 1, 7, (7, 0, 0, 0, 0, 0, 0)),
    "ios": ("HAS_APPLE_LAYER HAS_METAL HAS_GLES GLES_EAGL HAS_VULKAN",
            7, 0, 0, 0, (5, 2, 0, 0, 0, 0, 0)),
    "metal": ("HAS_APPLE_LAYER HAS_METAL", 1, 0, 0, 0, (1, 0, 0, 0, 0, 0, 0)),
    "android": ("HAS_GLES HAS_VULKAN", 6, 0, 0, 0, (0, 0, 0, 0, 0, 6, 0)),
    "ohos": ("PLATFORM_OHOS HAS_GLES HAS_VULKAN", 6, 0, 0, 0, (0, 0, 0, 0, 0, 0, 6)),
    "linux": ("HAS_GLES DESKTOP_GLES_WSI HAS_VULKAN DESKTOP_VULKAN_WSI HAS_DESKTOP_WINDOW "
              "UI_HOST_GLES UI_HOST_VULKAN", 6, 6, 6, 0, (0, 0, 0, 6, 6, 0, 0)),
    "unix": ("HAS_GLES DESKTOP_GLES_WSI HAS_VULKAN DESKTOP_VULKAN_WSI",
             6, 0, 0, 0, (0, 0, 0, 6, 6, 0, 0)),
    "gles": ("HAS_GLES DESKTOP_GLES_WSI", 2, 0, 0, 0, (0, 0, 0, 2, 2, 0, 0)),
    "offscreen": ("HAS_VULKAN", 4, 0, 0, 0, NONE),
    "d3d": ("HAS_D3D12 HAS_SKIA", 8, 0, 0, 0, (0, 0, 8, 0, 0, 0, 0)),
}

TARGETS = [
    ("Windows", "x86_64-w64-windows-gnu", "windows"),
    ("macOS", "arm64-apple-macos13", "mac"),
    ("Linux", "x86_64-linux-gnu", "linux"),
    ("Android", "aarch64-linux-android26", "android"),
    ("Wear OS", "armv7a-linux-androideabi26", "android"),
    ("iOS", "arm64-apple-ios16", "ios"),
    ("iPadOS", "arm64-apple-ios16", "ios"),
    ("watchOS", "arm64_32-apple-watchos9", "unsupported"),
    ("tvOS", "arm64-apple-tvos16", "metal"),
    ("visionOS", "arm64-apple-xros1.0", "metal"),
    ("HarmonyOS/OpenHarmony", "aarch64-linux-ohos", "ohos"),
    ("FreeBSD", "x86_64-unknown-freebsd", "unix"),
    ("NetBSD", "x86_64-unknown-netbsd", "unix"),
    ("OpenBSD", "x86_64-unknown-openbsd", "unix"),
    ("DragonFly BSD", "x86_64-unknown-dragonfly", "unix"),
    ("BSD", "x86_64-unknown-bsd", "unix"),
    ("Solaris", "x86_64-pc-solaris2.11", "unix"),
    ("AIX", "powerpc64-ibm-aix", "unsupported"),
    ("Haiku", "x86_64-unknown-haiku", "unsupported"),
    ("Cygwin", "x86_64-pc-cygwin", "unsupported"),
    ("Emscripten", "wasm32-unknown-emscripten", "unsupported"),
    ("WASI", "wasm32-wasi", "unsupported"),
    ("Generic", "arm-none-eabi", "unsupported"),
]


# Simulate packaged backends without requiring vendor headers on the build host.
# Bits follow the independent consumer's CPU, Metal pair, Vulkan pair, CUDA, DX, WebGPU.
TRACERS = {
    "unsupported": ("DISABLE_PATH_TRACING", 0),
    "windows": ("TRACER_HAS_VULKAN TRACER_HAS_CUDA TRACER_HAS_DIRECTX", 121),
    "mac": ("TRACER_HAS_METAL TRACER_HAS_VULKAN", 31),
    "ios": ("TRACER_HAS_METAL", 7),
    "metal": ("TRACER_HAS_METAL", 7),
    "linux": ("TRACER_HAS_VULKAN TRACER_HAS_CUDA", 57),
    "android": ("TRACER_HAS_VULKAN", 25),
    "ohos": ("TRACER_HAS_VULKAN", 25),
    "unix": ("TRACER_HAS_VULKAN", 25),
    "d3d": ("TRACER_HAS_DIRECTX", 65),
    "gles": ("", 1),
    "offscreen": ("TRACER_HAS_VULKAN", 25),
    "webgpu": ("TRACER_HAS_WEBGPU", 129),
    "cpu": ("", 1),
}


def verify(compiler, directory, triple, profile, tracer):
    """Check the target syntax and execute the resulting device-independent decision table."""
    defines, apis, shell, ui, skia, native = PROFILES[profile]
    trace_defines, trace_mask = TRACERS[tracer]
    expected = [apis, apis, apis if any(native) else 0, shell, ui, skia, *native]
    common = [compiler, "-std=c++20", "-fno-exceptions", "-fno-rtti", "-nostdinc++"]
    flags = [*common, "--target=" + triple, "-Wno-incompatible-sysroot", "-I.", "-Icomponents",
             *("-DNXR_" + entry for entry in defines.split()),
             *("-DNXR_" + entry for entry in trace_defines.split()),
             "-DNXR_EXPECT_TRACE=" + str(trace_mask),
             "-DNXR_EXPECT_PATHS=" + ",".join(map(str, expected))]
    sources = (SOURCE, TRACE, TEST)
    subprocess.run([*flags, "-fsyntax-only", *sources], cwd=ROOT, check=True)
    objects = []
    for source in sources:
        unit = directory / (source.stem + ".ii")
        subprocess.run([*flags, "-E", "-P", source, "-o", unit], cwd=ROOT, check=True)
        objects.append(unit)
    binary = directory / "support.exe"
    subprocess.run([*common, *objects, "-o", binary], check=True)
    subprocess.run([binary], check=True)


def main():
    """Emit a machine-readable coverage label distinguishing the test from live GPU checks."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="clang++")
    args = parser.parse_args()
    extra = [("Windows D3D12 only", TARGETS[0][1], "d3d"),
             ("Linux GLES only", TARGETS[2][1], "gles"),
             ("Vulkan headless", TARGETS[2][1], "offscreen"),
             ("macOS no backend", TARGETS[1][1], "unsupported")]
    results = []
    with tempfile.TemporaryDirectory(prefix="nerion-support-") as temporary:
        cases = [(name, triple, profile, profile) for name, triple, profile in TARGETS + extra]
        cases.extend((name + " minimal", triple, "unsupported", "unsupported")
                     for name, triple, profile in TARGETS if profile != "unsupported")
        cases.extend([("Emscripten WebGPU", "wasm32-unknown-emscripten", "unsupported", "webgpu"),
                      ("Headless CPU", "x86_64-linux-gnu", "unsupported", "cpu"),
                      ("Windows tracer disabled", TARGETS[0][1], "windows", "unsupported")])
        for name, triple, profile, tracer in cases:
            verify(args.cxx, Path(temporary), triple, profile, tracer)
            results.append(dict(target=name, triple=triple, profile=profile, tracer=tracer, passed=True))
    print(json.dumps(dict(check="target syntax and host-executed support queries", gpu=False,
                          systems=len(TARGETS), results=results), indent=2))


if __name__ == "__main__":
    main()
