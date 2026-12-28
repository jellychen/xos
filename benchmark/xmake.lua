includes("tests/nerion-support.lua")
if XOS_NERION_SUPPORT_ONLY then
    return
end

local glm_root = get_config("glm_root")
local glfw_root = get_config("glfw_root")
local jolt_root = get_config("jolt_root")
local has_jolt = (not NXR_FEATURES or NXR_FEATURES.jolt) and
    (has_config("jolt") or (jolt_root and jolt_root ~= ""))
local desktop_viewer = has_config("viewer") and is_plat("macosx")
local desktop_assets = path.join(os.scriptdir(), "samples", "desktop", "assets"):gsub("\\", "/")

if desktop_viewer and (not glfw_root or glfw_root == "") then
    add_requires("glfw 3.4")
end

if is_plat("android") then
    target("nxr_android_smoke")
        set_kind("shared")
        set_default(false)
        add_deps("nerion")
        add_files("samples/android/render-smoke.cc", "tests/draco-fixture.cc",
                  "tests/skin-state-fixture.cc")
        if glm_root and glm_root ~= "" then
            add_includedirs(path.join(glm_root, "include"))
        else
            add_packages("glm")
        end
        add_syslinks("android", "log")
        -- NativeActivity must resolve every linked dependency when Android loads the library.
        add_shflags("-Wl,--no-undefined")
    target_end()
end

local uikit_surface_hosts = {iphoneos = "ios", appletvos = "tvos", applexros = "visionos"}
local uikit_surface_host = uikit_surface_hosts[get_config("plat")]
if uikit_surface_host or is_plat("macosx", "windows", "mingw", "linux", "bsd") then
    target("nxr_surface_smoke")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("samples/surface/surface-smoke.cc")
        if is_plat("macosx") then
            add_files("samples/surface/macos/main.mm")
            add_frameworks("AppKit")
            add_mxflags("-fobjc-arc", {force = true})
        elseif uikit_surface_host then
            add_rules("xcode.application")
            set_values("xcode.bundle_identifier", "org.nxr.surface-smoke")
            add_files("samples/surface/ios/main.mm", "samples/surface/" .. uikit_surface_host .. "/Info.plist")
            add_frameworks("UIKit")
            add_mxflags("-fobjc-arc", {force = true})
        elseif is_plat("linux", "bsd") then
            add_files("samples/surface/linux/main.cc")
            if glfw_root and glfw_root ~= "" then
                add_includedirs(path.join(glfw_root, "include"))
                add_linkdirs(path.join(glfw_root, "lib"))
            end
            add_links("glfw")
        else
            add_files("samples/surface/windows/main.cc")
            add_defines("NOMINMAX", "_WIN32_WINNT=0x0A00")
            add_syslinks("user32", "dwmapi", "avrt")
        end
    target_end()
end

if is_plat("macosx") and (not NXR_FEATURES or NXR_FEATURES.metal) then
    target("nerion_host_texture_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("samples/host-texture/metal.mm")
        add_mxflags("-fobjc-arc", {force = true})
        add_tests("nerion-host-texture")
    target_end()
end

local gles_headers = get_config("angle_headers") or ""
local native_egl = is_plat("android") or (is_plat("linux") and
    (has_config("nerion_system_gles_headers") or get_config("gles_link") == "system"))
if (native_egl or (is_plat("macosx", "windows", "mingw", "linux") and gles_headers ~= ""))
    and (not NXR_FEATURES or NXR_FEATURES.gles) then
    target("nerion_host_gles_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("samples/host-texture/gles.cc")
        if is_plat("windows", "mingw") then
            add_defines("NOMINMAX")
        end
        if gles_headers ~= "" then
            add_includedirs(gles_headers)
        end
    target_end()
end

local raster_vulkan = get_config("vulkan")
if is_plat("macosx", "windows", "linux") and (not NXR_FEATURES or NXR_FEATURES.vulkan)
    and (raster_vulkan == true or raster_vulkan == "y" or
         (get_config("nerion_backends") or "auto") ~= "auto" and NXR_FEATURES and NXR_FEATURES.vulkan) then
    target("nerion_host_vulkan_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("samples/host-texture/vulkan.cc")
        if is_plat("windows") then
            -- The fixture creates its own host instance through the Vulkan SDK import library.
            add_links("vulkan-1")
        end
        local headers = get_config("vulkan_headers")
        if headers and headers ~= "" then
            add_sysincludedirs(headers)
        elseif os.getenv("VULKAN_SDK") then
            add_sysincludedirs(path.join(os.getenv("VULKAN_SDK"), is_plat("windows") and "Include" or "include"))
        end
    target_end()
end

if is_plat("windows", "mingw") and NXR_FEATURES and NXR_FEATURES.d3d12 then
    target("nerion_d3d12_host_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/nerion-d3d12-host.cc")
        local glm = get_config("glm_root")
        if glm and glm ~= "" then
            add_sysincludedirs(path.join(glm, "include"))
        else
            add_packages("glm")
        end
        add_defines("_WIN32_WINNT=0x0A00")
        add_syslinks("user32")
    target_end()
end

if is_plat("macosx", "windows", "mingw", "linux") then
    target("nerion_raster_comparison")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/nerion-raster-comparison.cc")
    target_end()
    target("nerion_headless_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/headless-smoke.cc")
    target_end()
    if has_jolt then
        target("physics_tests")
            set_kind("binary")
            set_default(false)
            add_deps("nerion")
            add_files("tests/physics_tests.cc")
            add_tests("physics")
        target_end()
    end
    target("nerion_api_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/scene-api.cc")
        add_tests("nerion-api")
    target_end()
    target("nerion_geometry_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/built-in-geometries.cc")
        add_tests("nerion-geometries")
    target_end()
    target("nerion_composition_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/multi-view-composition.cc")
        if glm_root and glm_root ~= "" then
            add_includedirs(path.join(glm_root, "include"))
        else
            add_packages("glm")
        end
        add_tests("nerion-composition")
    target_end()
    target("nerion_volume_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/volume-projection.cc")
        add_tests("nerion-volume")
    target_end()
    target("nerion_coordinate_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/coordinate.cc")
        if glm_root and glm_root ~= "" then
            add_includedirs(path.join(glm_root, "include"))
        else
            add_packages("glm")
        end
    target_end()
    target("nerion_inspect_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/inspect.cc")
    target_end()
    target("nerion_transformer_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/transformer.cc")
        if glm_root and glm_root ~= "" then
            add_includedirs(path.join(glm_root, "include"))
        else
            add_packages("glm")
        end
    target_end()
    target("nerion_environment_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/environment-rotation.cc")
        if not NXR_FEATURES or NXR_FEATURES.path_tracing then
            add_defines("NXR_ENVIRONMENT_TRACING")
        end
    target_end()
    target("nerion_scene_replay")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/three-scene-replay.cc", "tests/official-room.cc")
        if not NXR_FEATURES or NXR_FEATURES.path_tracing then
            add_defines("NXR_REPLAY_TRACING")
            add_files("tracer/trace-replay.cc")
        end
    target_end()
    target("render_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/render_tests.cc", "tests/lit-scenes.cc", "tests/mesh-instance-bench.cc",
                  "tests/draco-fixture.cc", "tests/draw-range.cc", "tests/morph-culling.cc")
        add_files("tests/webp-fixture.cc", "tests/avif-fixture.cc", "tests/normal-tangent-fixture.cc",
                  "tests/material-variants-fixture.cc", "tests/animation-blend-fixture.cc",
                  "tests/animation-warp-fixture.cc",
                  "tests/world-line-benchmark.cc", "tests/rect-area-fixture.cc", "tests/batch-guide-fixture.cc",
                  "tests/scene-helpers-fixture.cc",
                  "tests/asset-lifetime-fixture.cc", "tests/skin-state-fixture.cc",
                  "tests/cube-camera-fixture.cc", "tests/indirect-history-fixture.cc",
                  "tests/dense-world-visibility.cc",
                  "tests/reflection-history-fixture.cc", "tests/glass-benchmark.cc",
                  "tests/official-cube.cc", "tests/official-rect-area.cc", "tests/official-soldier.cc",
                  "tests/official-camera-array.cc", "tests/official-helpers.cc",
                  "tests/official-morph.cc",
                  "tests/official-horse.cc", "tests/official-gltf-instancing.cc",
                  "tests/official-afterimage.cc", "tests/official-obj.cc",
                  "tests/official-instancing-dynamic.cc", "tests/official-instancing-morph.cc",
                  "tests/official-instancing-performance.cc",
                  "tests/official-transmission.cc", "tests/official-gltf-lamp.cc",
                  "tests/official-gltf-room.cc", "tests/official-room.cc",
                  "tests/object-outline-fixture.cc")
        if glm_root and glm_root ~= "" then
            add_includedirs(path.join(glm_root, "include"))
        else
            add_packages("glm")
        end
        add_defines('NXR_TEXTURE_FIXTURES="' .. path.join(os.scriptdir(), "tests", "assets"):gsub("\\", "/") .. '"')
        add_defines('NXR_DESKTOP_ASSETS="' .. desktop_assets .. '"')
        local samba_fonts = path.join(os.scriptdir(), "ui", "samples", "design", "dashboard", "assets")
        add_defines('NXR_SAMBA_FONT_ASSETS="' .. samba_fonts:gsub("\\", "/") .. '"')
        if is_plat("windows", "mingw") and has_config("skia_d3d12") and
            NXR_FEATURES and NXR_FEATURES.d3d12 then
            add_defines("NXR_SAMBA_DIRECTWRITE")
        end
        add_tests("render")
    target_end()
    target("compositor_bench")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        if glm_root and glm_root ~= "" then
            add_includedirs(path.join(glm_root, "include"))
        else
            add_packages("glm")
        end
        add_files("tests/compositor_bench.cc")
    target_end()
end

if desktop_viewer then
    target("viewer")
        set_kind("binary")
        add_deps("nerion")
        add_files("samples/desktop/main.mm", "samples/desktop/model-orbit.cc")
        add_defines('NXR_DESKTOP_ASSETS="' .. desktop_assets .. '"')
        add_mxflags("-fobjc-arc", {force = true})
        add_frameworks("Cocoa", "IOKit")
        if glfw_root and glfw_root ~= "" then
            add_includedirs(path.join(glfw_root, "include"))
            add_linkdirs(path.join(glfw_root, "lib"))
            add_links("glfw3")
        else
            add_packages("glfw")
        end
    target_end()
end

if is_plat("macosx", "windows", "mingw", "linux") and (not NXR_FEATURES or NXR_FEATURES.path_tracing) then
    target("nerion_quality")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tracer/quality.cc")
        if glm_root and glm_root ~= "" then
            add_includedirs(path.join(glm_root, "include"))
        else
            add_packages("glm")
        end
    target_end()

    target("nerion_tracer_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tracer/tracer-tests.cc")
        -- The standalone traversal benchmark calls into the Metal object
        -- directly. A Vulkan-only macOS build does not link that object.
        if is_plat("macosx") and ((get_config("nerion_backends") or "auto") == "auto" or
            (NXR_FEATURES and NXR_FEATURES.metal)) then
            add_defines("NXR_TEST_METAL_TRACER")
        end
        if glm_root and glm_root ~= "" then
            add_includedirs(path.join(glm_root, "include"))
        else
            add_packages("glm")
        end
        add_tests("nerion-tracer")
    target_end()
end
