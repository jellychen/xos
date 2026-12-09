local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("nerion")
    set_version("0.1.0")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    includes("../../common/build-options.lua")
    includes("options.lua")
    includes("../../common/xmake.lua")
end

local tbb_root = get_config("tbb_root")
local nerion_parallel = has_config("nerion_parallel")
local glm_root = get_config("glm_root")
local stb_root = get_config("stb_root")
local skia_root = get_config("skia_root")
local has_skia = skia_root and skia_root ~= ""
local bullet_root = get_config("bullet_root")
local has_bullet = has_config("bullet") or (bullet_root and bullet_root ~= "")
local angle_headers = get_config("angle_headers")
local has_angle_headers = angle_headers and angle_headers ~= ""
local gles_link = get_config("gles_link") or "auto"
if gles_link == "auto" then
    gles_link = is_plat("android") and "system" or "dynamic"
end
if nerion_parallel and (not tbb_root or tbb_root == "") and
    not has_config("common_onetbb") and not has_config("ui_onetbb") then
    add_requires("tbb 2022.1.0")
end
if not glm_root or glm_root == "" then
    add_requires("glm 1.0.3", {configs = {header_only = true}})
end
if not stb_root or stb_root == "" then
    add_requires("stb 2026.03.18")
end
if has_bullet and (not bullet_root or bullet_root == "") then
    add_requires("bullet3 3.25", {configs = {shared = false, double_precision = false}})
end

target("nerion")
    add_files("system-support.cc")
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_languages("c11", "cxx20")
    add_deps("common")
    if is_plat("android") then
        -- The host links this archive into a JNI or NativeActivity shared library.
        add_cxflags("-fPIC")
    end
    add_installfiles("postprocess/pass/smaa-license.txt", "postprocess/pass/three-license.txt",
        "adapter/rect-area-ltc-license.txt",
        "asset/draco/draco-license.txt", "asset/gltf/cgltf-license.txt",
        "asset/webp/webp-license.txt", "asset/webp/webp-patents.txt",
        "asset/webp/webp-authors.txt",
        "asset/avif/libavif-license.txt", "asset/avif/dav1d-license.txt",
        "asset/meshopt/meshoptimizer-license.txt",
        "asset/ktx2/basis-license.txt", "asset/ktx2/basis-notice.txt",
        "asset/ktx2/zstd-license.txt",
        {prefixdir = "share/nerion/licenses"})
    add_includedirs("../..", "..", {public = true})
    add_headerfiles("(*.h)", "(core/*.h)", "(core/spatial/*.h)", "(view/*.h)",
        "(adapter/backend/backend.h)", "(compositor/frame-status.h)",
        "(adapter/backend/gles/gles-binding.h)",
        "(platform/*.h)", "(platform/apple/*.h)",
        "(renderable/*.h)",
        "(scene/geometry.h)", "(scene/primitives.h)", "(scene/primitive/*.h)", "(scene/query/*.h)", "(scene/group.h)", "(scene/mesh.h)",
        "(scene/geometry-attributes.h)", "(scene/geometry-bounds.h)", "(scene/geometry-group.h)",
        "(scene/draw-range.h)",
        "(scene/primitive-topology.h)",
        "(scene/layers.h)", "(scene/lod.h)", "(scene/lod-level.h)",
        "(scene/morph-channel.h)", "(scene/morph-target.h)", "(scene/morph-weights.h)",
        "(scene/material/*.h)", "(scene/ibl/environment.h)",
        "(scene/ibl/environment-box.h)",
        "(scene/object-3d.h)",
        "(scene/object-outline.h)",
        "(scene/light/*.h)", "(scene/camera/*.h)", "(scene/scene.h)", "(scene/scene-bounds.h)",
        "(scene/clipping-plane.h)",
        "(scene/texture-color-space.h)", "(scene/texture-coordinates.h)",
        "(scene/texture-sampling.h)",
        "(scene/texture.h)",
        "(scene/fog/*.h)",
        "(scene/cube-texture.h)",
        "(scene/cube-render-target.h)",
        "(scene/vertex.h)", "(scene/extrude-options.h)", {prefixdir = "nerion"})
    add_files("isolated.cc", "core/spatial/*.cc", "platform/*.cc", "scene/*.cc",
        "view/*.cc", "compositor/*.cc", "adapter/*.cc",
        "asset/*/*.cc", "utils/*.cc", "animation/*.cc", "scene/ibl/*.cc",
        "scene/camera/*.cc", "scene/light/*.cc", "scene/primitive/*.cc", "scene/query/*.cc",
        "scene/material/*.cc", "renderable/*.cc")
    add_files("asset/ktx2/vendor/transcoder/basisu_transcoder.cc",
        "asset/ktx2/vendor/zstd/zstddeclib.c")
    -- Keep the bundled decoder symbols separate from any Draco library used by the host.
    add_files("asset/draco/vendor/draco/**.cc", "asset/draco/primitive.cc", {
        defines = "draco=XOS::Nerion::Detail::Draco",
        sysincludedirs = path.join(os.scriptdir(), "asset/draco/vendor")
    })
    add_files("asset/webp/vendor/src/**.c")
    add_sysincludedirs("asset/gltf/vendor", "asset/webp/vendor")
    local avif_vendor = "asset/avif/vendor/"
    local avif_include = path.join(os.scriptdir(), avif_vendor)
    local avif_defines = {"AVIF_CODEC_DAV1D=1"}
    if is_plat("macosx", "iphoneos") then
        table.insert(avif_defines, "_DARWIN_C_SOURCE=1")
    elseif is_plat("linux", "android") then
        table.insert(avif_defines, "_POSIX_C_SOURCE=200809L")
        add_syslinks("m", {public = true})
    end
    -- Compile the portable decoder and the upstream image scaler into the same static archive.
    add_files(avif_vendor .. "libavif/src/*.c", avif_vendor .. "libavif/third_party/libyuv/source/*.c",
        avif_vendor .. "dav1d/src/*.c", avif_vendor .. "dav1d/bitdepth/*.c", {
            defines = avif_defines,
            sysincludedirs = {path.join(avif_include, "libavif/include"),
                path.join(avif_include, "libavif/third_party/libyuv/include"),
                path.join(avif_include, "dav1d"), path.join(avif_include, "dav1d/include")}
        })
    -- The wrappers compile each template separately with 8-bit and 16-bit sample storage.
    remove_files(avif_vendor .. "dav1d/src/*_tmpl.c")
    add_headerfiles("(asset/model/*.h)",
        "(asset/gaussian/*.h)",
        "(asset/gltf/gltf-loader.h)", "(asset/gltf/gltf-asset.h)",
        "(asset/fbx/fbx-loader.h)", "(asset/obj/obj-loader.h)",
        "(animation/*.h)", "(postprocess/post-effect.h)",
        "(postprocess/post-capture.h)",
        "(postprocess/ssao-options.h)",
        "(postprocess/sao-options.h)",
        "(postprocess/gtao-options.h)",
        "(postprocess/ssr-options.h)",
        "(postprocess/fullscreen-shader.h)",
        "(postprocess/shader-options.h)",
        "(postprocess/shader-sources.h)",
        "(postprocess/glitch-options.h)",
        "(postprocess/output-transform.h)", "(postprocess/tone-mapping.h)",
        "(postprocess/color-lut.h)", "(postprocess/halftone-options.h)",
        "(postprocess/unreal-bloom-options.h)",
        "(postprocess/ssaa-options.h)",
        "(postprocess/render-pixelated-options.h)",
        "(postprocess/outline-options.h)",
        "(postprocess/taa-options.h)",
        "(postprocess/screen-space-reflection-options.h)",
        "(postprocess/screen-space-indirect-light-options.h)",
        "(postprocess/screen-space-ambient-occlusion-options.h)",
        "(scene/skin.h)", "(scene/skin-vertex.h)", {prefixdir = "nerion"})
    add_files("postprocess/*.cc", "postprocess/pass/*.cc")
    add_files("physics/collider.cc", "physics/rigid-body-options.cc")
    add_headerfiles("(physics/collider.h)", "(physics/physics-body-properties.h)",
        "(physics/rigid-body-options.h)", "(physics/world-options.h)", {prefixdir = "nerion"})
    if has_bullet then
        add_defines("NXR_HAS_BULLET", {public = true})
        add_files("physics/physics-world.cc", "physics/rigid-body.cc")
        add_headerfiles("(physics/physics-world.h)",
            "(physics/ray-hit.h)", "(physics/rigid-body.h)", {prefixdir = "nerion"})
        if bullet_root and bullet_root ~= "" then
            add_sysincludedirs(path.join(bullet_root, "include", "bullet"))
            add_linkdirs(path.join(bullet_root, "lib"), {public = true})
            add_links("BulletDynamics", "BulletCollision", "LinearMath", {public = true})
        else
            add_packages("bullet3", {public = true})
        end
    end
    if has_skia then
        local skia_libdir = get_config("skia_libdir") or ""
        add_defines("NXR_HAS_SKIA", "SK_GANESH", {public = true})
        add_sysincludedirs(skia_root, {public = true})
        add_linkdirs(skia_libdir ~= "" and skia_libdir or path.join(skia_root, "lib"), {public = true})
        add_links(get_config("skia_libs"):split(","), {public = true})
        add_files("adapter/skia/*.cc")
    end
    if nerion_parallel then
        add_defines("NXR_NERION_PARALLEL")
        if tbb_root and tbb_root ~= "" then
            local tbb_libdir = path.join(tbb_root, "lib")
            local tbb_lib = "tbb"
            if is_plat("windows", "mingw") then
                -- Match external oneTBB distributions that ship versioned import libraries.
                if os.isfile(path.join(tbb_libdir, "tbb12.lib")) or
                    os.isfile(path.join(tbb_libdir, "libtbb12.dll.a")) then
                    tbb_lib = "tbb12"
                end
                add_defines("__TBB_NO_IMPLICIT_LINKAGE")
            else
                add_rpathdirs(tbb_libdir, {public = true})
            end
            add_includedirs(path.join(tbb_root, "include"))
            add_linkdirs(tbb_libdir, {public = true})
            add_links(tbb_lib, {public = true})
        else
            add_packages("tbb", {public = true})
        end
    end
    if glm_root and glm_root ~= "" then
        add_includedirs(path.join(glm_root, "include"))
    else
        add_packages("glm")
    end
    if stb_root and stb_root ~= "" then
        add_sysincludedirs(path.join(stb_root, "include"))
    else
        add_packages("stb")
    end
    if is_plat("macosx", "iphoneos") then
        add_files("adapter/backend/metal/device.mm",
            "adapter/backend/metal/mesh-stream.mm",
            "platform/apple/surface.mm")
        add_defines("NXR_HAS_METAL")
        add_mxflags("-fobjc-arc", {force = true})
        add_frameworks("CoreFoundation", "Foundation", "Metal", "QuartzCore", {public = true})
        if has_skia then
            add_defines("SK_METAL")
            add_files("adapter/backend/metal/skia-context.mm")
            add_frameworks("CoreGraphics", "CoreText", "ImageIO", "IOSurface", {public = true})
            if is_plat("macosx") then
                add_frameworks("AppKit", "OpenGL", {public = true})
            end
        end
    end
    if has_angle_headers or is_plat("android") then
        if has_angle_headers then
            add_includedirs(angle_headers)
        end
        add_defines("NXR_HAS_GLES")
        add_files("adapter/backend/gles/*.cc")
        if has_skia then
            add_defines("SK_GL")
        else
            remove_files("adapter/backend/gles/skia-context.cc")
        end
        if gles_link == "system" then
            add_defines("NXR_GLES_LINKED")
            add_syslinks("EGL", is_plat("android") and "GLESv3" or "GLESv2", {public = true})
        elseif gles_link == "angle" then
            add_defines("NXR_GLES_LINKED", "NXR_GLES_LINKED_ANGLE", "KHRONOS_STATIC")
            local directory = get_config("angle_libdir")
            if directory and directory ~= "" then
                add_linkdirs(directory, {public = true})
                if is_plat("macosx", "linux") then
                    add_rpathdirs(directory, {public = true})
                end
            end
            add_links(get_config("angle_libs"):split(","), {public = true})
        end
        if is_plat("android", "linux") then
            add_syslinks("dl", {public = true})
        end
    end
    if has_config("vulkan") then
        local sdk = os.getenv("VULKAN_SDK") or ""
        local headers = get_config("vulkan_headers") or ""
        local library = get_config("vulkan_libdir") or ""
        if headers == "" and sdk ~= "" then
            headers = path.join(sdk, is_plat("windows") and "Include" or "include")
        end
        if library == "" and sdk ~= "" then
            library = path.join(sdk, is_plat("windows") and "Lib" or "lib")
        end
        if headers ~= "" then
            add_sysincludedirs(headers)
        end
        if library ~= "" then
            add_linkdirs(library, {public = true})
            if is_plat("macosx", "linux") then
                add_rpathdirs(library, {public = true})
            end
        end
        add_defines("NXR_HAS_VULKAN")
        add_files("adapter/backend/vulkan/*.cc")
        if has_skia then
            add_defines("SK_VULKAN")
        else
            remove_files("adapter/backend/vulkan/skia-context.cc")
        end
        if is_plat("macosx", "iphoneos") then
            add_defines("VK_USE_PLATFORM_METAL_EXT")
        elseif is_plat("windows") then
            add_defines("NOMINMAX")
        elseif is_plat("android") then
            add_defines("VK_USE_PLATFORM_ANDROID_KHR")
        end
        add_links(is_plat("windows") and "vulkan-1" or "vulkan", {public = true})
    end
target_end()

if standalone then
    includes("../../benchmark/xmake.lua")
end
