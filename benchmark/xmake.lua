local glm_root = get_config("glm_root")
local glfw_root = get_config("glfw_root")
local bullet_root = get_config("bullet_root")
local has_bullet = has_config("bullet") or (bullet_root and bullet_root ~= "")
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

if is_plat("macosx", "iphoneos", "windows") then
    target("nxr_surface_smoke")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("samples/surface/surface-smoke.cc")
        if is_plat("macosx") then
            add_files("samples/surface/appkit-main.mm")
            add_frameworks("AppKit")
            add_mxflags("-fobjc-arc", {force = true})
        elseif is_plat("iphoneos") then
            add_rules("xcode.application")
            set_values("xcode.bundle_identifier", "org.nxr.surface-smoke")
            add_files("samples/surface/uikit-main.mm", "samples/surface/Info.plist")
            add_frameworks("UIKit")
            add_mxflags("-fobjc-arc", {force = true})
        else
            add_files("samples/surface/win32-main.cc")
            add_defines("NOMINMAX", "_WIN32_WINNT=0x0A00")
            add_syslinks("user32")
        end
    target_end()
end

if is_plat("macosx", "windows", "linux") then
    if has_bullet then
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
    target("render_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion")
        add_files("tests/render_tests.cc", "tests/lit-scenes.cc", "tests/mesh-instance-bench.cc",
                  "tests/draco-fixture.cc", "tests/draw-range.cc", "tests/morph-culling.cc")
        add_files("tests/webp-fixture.cc", "tests/avif-fixture.cc", "tests/normal-tangent-fixture.cc",
                  "tests/material-variants-fixture.cc", "tests/animation-blend-fixture.cc",
                  "tests/animation-warp-fixture.cc",
                  "tests/world-line-benchmark.cc", "tests/rect-area-fixture.cc",
                  "tests/asset-lifetime-fixture.cc", "tests/skin-state-fixture.cc",
                  "tests/cube-camera-fixture.cc", "tests/indirect-history-fixture.cc",
                  "tests/reflection-history-fixture.cc", "tests/glass-benchmark.cc",
                  "tests/official-cube.cc", "tests/official-rect-area.cc", "tests/official-soldier.cc",
                  "tests/official-instancing-dynamic.cc", "tests/official-instancing-morph.cc",
                  "tests/official-transmission.cc", "tests/official-gltf-lamp.cc",
                  "tests/object-outline-fixture.cc")
        if glm_root and glm_root ~= "" then
            add_includedirs(path.join(glm_root, "include"))
        else
            add_packages("glm")
        end
        add_defines('NXR_TEXTURE_FIXTURES="' .. path.join(os.scriptdir(), "tests", "assets"):gsub("\\", "/") .. '"')
        add_defines('NXR_DESKTOP_ASSETS="' .. desktop_assets .. '"')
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
