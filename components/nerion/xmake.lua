local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("nerion")
    set_version("0.1.0")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    includes("../../common/build-options.lua")
    includes("options.lua")
    includes("../../common/platform.lua")
end

-- Resolve the cross target before adding any host SDKs, libraries or rendering dependencies.
local platform = XOS_COMMON_PLATFORM or xos_common_platform(get_config("plat") or os.host(),
    get_config("target_os"), get_config("toolchain"))
local system = platform.system
local wasi_target = system == "wasi"
local wasm_target = system == "emscripten" or wasi_target
-- The first standalone option scan runs before is_plat() knows the host. Use
-- the normalized target so full builds expose their SDK options on a clean checkout.
local apple_gpu_target = platform.apple and system ~= "watchos"
local windows_target = platform.windows
local desktop_wsi = table.contains({"linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly",
    "solaris"}, system)
local ohos_target = system == "harmony"
local android_target = system == "android"
local raster_target = windows_target or apple_gpu_target or desktop_wsi or android_target or ohos_target

rule("xos.nerion.dependencies")
    before_build(function (target)
        -- The first top-level source can save its dependency file before any subdirectory exists.
        os.mkdir(target:dependir())
    end)
rule_end()

-- CPU scene and tracer consumers can explicitly retain the full library on non-raster systems.
local support_only = get_config("nerion_support_only")
XOS_NERION_SUPPORT_ONLY = support_only == true or support_only == "y" or
    (not raster_target and (support_only == nil or support_only == "auto"))
if XOS_NERION_SUPPORT_ONLY then
    target("nerion")
        set_kind("static")
        add_rules("xos.nerion.dependencies")
        add_files("system-support.cc", "tracer/trace-support.cc")
        add_defines("NXR_DISABLE_PATH_TRACING")
        add_headerfiles("(tracer/trace-backend.h)", "(tracer/trace-support.h)", {prefixdir = "nerion"})
        add_includedirs("../..", "..", {public = true})
        add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
        add_headerfiles("(system-support.h)", "(platform/surface-kind.h)",
            "(adapter/backend/backend.h)", {prefixdir = "nerion"})
    target_end()
    if standalone then
        includes("../../benchmark/tests/nerion-support.lua")
    end
    return
end

if standalone then
    includes("../../common/xmake.lua")
end

-- The UI-only profile includes Nerion before resolving its view list. The embedded
-- renderer has no dependent views, so its configured switch also resolves that profile.
local desktop_shell = not standalone and XOS_BUILD_UI_NERION and is_plat("macosx", "linux", "windows")
local ui_views = XOS_UI_ENABLED_VIEWS
if desktop_shell and has_config("ui_only") and not ui_views then
    includes("../ui/xmake.config.lua")
    ui_views = XOS_UI_VIEWS
end

includes("xmake.config.lua")
local use = NXR_FEATURES
-- Keep the existing feature defaults unless a packager supplies an explicit allowlist.
local selection = get_config("nerion_backends") or "auto"
local explicit_backends = selection ~= "auto"
local requested = {}
local selection_error
if explicit_backends then
    for token in (selection .. ","):gmatch("(.-),") do
        local backend = token:trim():lower()
        if not table.contains({"metal", "gles", "vulkan", "d3d12"}, backend) then
            selection_error = "Unknown entry '" .. token .. "' in --nerion_backends (metal,gles,vulkan,d3d12)"
            break
        elseif not use[backend] then
            selection_error = backend .. " is disabled in nerion/xmake.config.lua"
            break
        end
        requested[backend] = true
    end
    for _, backend in ipairs({"metal", "gles", "vulkan", "d3d12"}) do
        use[backend] = use[backend] and requested[backend] == true
    end
end
local has_gltf = use.gltf or use.glb
local tbb_root = get_config("tbb_root")
local nerion_parallel = use.parallel and has_config("nerion_parallel") and not wasm_target
local glm_root = get_config("glm_root")
local stb_root = get_config("stb_root")
local skia_root = get_config("skia_root")
local has_skia = raster_target and use.skia and skia_root and skia_root ~= ""
local jolt_root = get_config("jolt_root")
local has_jolt = use.jolt and (has_config("jolt") or (jolt_root and jolt_root ~= ""))
local angle_headers = get_config("angle_headers")
local has_angle_headers = angle_headers and angle_headers ~= ""
local gles_link = get_config("gles_link") or "auto"
if gles_link == "auto" then
    local native_mobile = android_target or ohos_target or (is_plat("iphoneos") and not has_angle_headers)
    gles_link = native_mobile and "system" or "dynamic"
end
local native_eagl = is_plat("iphoneos") and gles_link == "system"
local desktop_gles = desktop_wsi and
    (has_config("nerion_system_gles_headers") or gles_link == "system")
local gles_available = raster_target and
    (native_eagl or desktop_gles or has_angle_headers or android_target or ohos_target)
local nerion_tbb_package = nerion_parallel and (not tbb_root or tbb_root == "") and
    not has_config("common_onetbb") and not has_config("ui_onetbb")
if nerion_tbb_package then
    add_requires("tbb 2022.1.0")
end
if not glm_root or glm_root == "" then
    add_requires("glm 1.0.3", {configs = {header_only = true}})
end
if not stb_root or stb_root == "" then
    add_requires("stb 2026.03.18")
end
if has_jolt and (not jolt_root or jolt_root == "") then
    add_requires("joltphysics v5.6.0", {configs = {shared = false, rtti = true}})
end

-- A standalone scene loader only needs the exact kernel and exchange codecs. Share
-- these objects with Sr3D even when the UI-only build omits the full CAD library.
local cad = use.cad and not wasm_target and (windows_target or desktop_wsi or system=="macosx" or is_plat("macosx"))
    and os.isfile(path.join(os.scriptdir(), "../turbo-shape/solid/io/geometry.h"))
if cad then
    if not standalone and not has_config("ui_only") and XOS_COMPONENTS and
        XOS_COMPONENTS["turbo-shape"] and get_config("turbo-shape")~=false and has_config("turbo_shape_solid") then
        XOS_NERION_CAD_KERNEL = "turbo-shape"
    else
        XOS_NERION_CAD_KERNEL = "nerion-cad-kernel"
        target("nerion-cad-kernel")
            set_kind("static")
            set_default(false)
            set_languages("cxx20")
            set_exceptions("cxx")
            add_defines("TS_SERIAL=1","GLM_ENABLE_EXPERIMENTAL")
            add_includedirs("../turbo-shape")
            if glm_root and glm_root ~= "" then
                add_includedirs(path.join(glm_root,"include"))
            else
                add_packages("glm")
            end
            add_files("../turbo-shape/solid/**.cc","../turbo-shape/base/io/mesh/*.cc")
        target_end()
    end
end

target("nerion")
    if cad then
        add_deps(XOS_NERION_CAD_KERNEL)
        add_files("asset/surface/*.cc", {includedirs=path.join(os.scriptdir(), "../turbo-shape"), defines="GLM_ENABLE_EXPERIMENTAL"})
        add_installfiles("../turbo-shape/solid/NOTICE", "../turbo-shape/solid/LICENSE",
            {prefixdir="share/nerion/licenses/turbo-shape-solid"})
    else
        add_defines("NXR_DISABLE_CAD", {public=true})
    end
    add_headerfiles("(asset/surface/*.h)", {prefixdir="nerion"})
    add_rules("xos.nerion.dependencies")
    add_files("system-support.cc")
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_languages("c11", "cxx20")
    add_deps("common")
    if android_target then
        -- The host links this archive into a JNI or NativeActivity shared library.
        add_cxflags("-fPIC")
        add_files("platform/android/surface.cc")
        add_headerfiles("(platform/android/surface.h)", {prefixdir = "nerion"})
        add_syslinks("android", {public = true})
    end
    if ohos_target then
        add_defines("NXR_PLATFORM_OHOS", "OHOS_PLATFORM")
    end
    -- Only advertise integrations built by the parent UI project.
    if desktop_shell and ui_views then
        add_defines("NXR_HAS_DESKTOP_WINDOW")
        if ui_views.nerion_view then
            if is_plat("macosx") and has_config("ui_macos_metal") then
                add_defines("NXR_UI_HOST_METAL")
            elseif is_plat("linux", "windows") then
                add_defines("NXR_UI_HOST_GLES")
                if has_config("ui_vulkan") then
                    add_defines("NXR_UI_HOST_VULKAN")
                end
                if windows_target and has_config("ui_windows_d3d") then
                    add_defines("NXR_UI_HOST_D3D12")
                end
            end
        end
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
    add_headerfiles("(*.h)", "(tracer/tracer.h)", "(tracer/trace-options.h)",
        "(tracer/trace-support.h)", "(tracer/trace-denoise-quality.h)", "(tracer/trace-sampling.h)",
        "(tracer/trace-backend.h)", "(tracer/trace-result.h)", "(tracer/trace-backend-support.h)",
        "(tracer/trace-device-info.h)", "(tracer/trace-capabilities.h)", "(tracer/trace-cancellation.h)",
        "(tracer/trace-callbacks.h)", "(tracer/trace-progress.h)", "(tracer/trace-error.h)", "(tracer/trace-initialization.h)", "(core/*.h)", "(core/spatial/*.h)", "(view/*.h)",
        "(adapter/backend/backend.h)", "(compositor/frame-status.h)",
        "(adapter/backend/gles/gles-binding.h)",
        "(platform/*.h)", "(platform/apple/*.h)",
        "(renderable/*.h)", "(scene/helper/*.h)", "(scene/helpers.h)",
        "(scene/geometry.h)", "(scene/primitives.h)", "(scene/primitive/*.h)", "(scene/query/*.h)", "(scene/group.h)", "(scene/mesh.h)",
        "(scene/geometry-attributes.h)", "(scene/geometry-bounds.h)", "(scene/geometry-group.h)",
        "(scene/draw-range.h)",
        "(scene/primitive-topology.h)",
        "(scene/layers.h)", "(scene/lod.h)", "(scene/lod-level.h)",
        "(scene/morph-channel.h)", "(scene/morph-target.h)", "(scene/morph-weights.h)",
        "(scene/material/*.h)", "(scene/ibl/environment.h)",
        "(scene/ibl/environment-box.h)", "(scene/ibl/environment-lobe.h)",
        "(scene/object-3d.h)", "(scene/object-transform.h)",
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
    for _, feature in ipairs({"gltf", "glb", "fbx", "obj", "gaussian", "draco", "meshopt",
        "webp", "avif", "ktx2", "path_tracing"}) do
        if not use[feature] then
            add_defines("NXR_DISABLE_" .. feature:upper(), {public = true})
        end
    end
    add_files("isolated.cc", "core/spatial/*.cc", "platform/*.cc", "scene/*.cc",
        "view/*.cc", "compositor/*.cc", "adapter/*.cc",
        "asset/geometry/*.cc", "asset/image/*.cc", "asset/model/*.cc",
        "utils/*.cc", "animation/*.cc", "scene/ibl/*.cc",
        "scene/camera/*.cc", "scene/light/*.cc", "scene/primitive/*.cc", "scene/query/*.cc",
        "scene/material/*.cc", "scene/helper/*.cc", "renderable/*.cc")
    on_load(function (target)
        if nerion_tbb_package and target:is_plat("macosx") then
            local package = target:pkg("tbb")
            if package then
                target:add("rpathdirs", path.join(package:installdir(), "lib"), {public = true})
            end
        end
        if has_jolt and jolt_root and jolt_root ~= "" and target:is_plat("windows") and
            target:has_tool("cxx", "cl") then
            target:add("defines", "JPH_FLOATING_POINT_EXCEPTIONS_ENABLED")
        end
        if selection_error then
            raise("%s", selection_error)
        end
        if explicit_backends then
            if requested.d3d12 and not windows_target then
                raise("D3D12 requires a Windows target")
            end
            if requested.metal and not apple_gpu_target then
                raise("Metal requires an Apple GPU target")
            end
            if requested.gles and not gles_available then
                raise("GLES needs target EGL/GLES headers, --angle_headers, or the native iOS SDK")
            end
            if requested.gles and is_plat("macosx") and gles_link == "system" then
                raise("macOS requires an EGL/GLES provider such as ANGLE. Native EAGL is available on iOS.")
            end
            if requested.vulkan and (get_config("vulkan") == "n" or get_config("vulkan") == false) then
                raise("--vulkan=n conflicts with vulkan in --nerion_backends")
            end
            if requested.vulkan and not raster_target then
                raise("The selected platform has no Nerion Vulkan presentation adapter")
            end
        end
        if use.path_tracing then
            target:add("includedirs", path.join(target:autogendir(), "tracer"))
        end
    end)
    if use.path_tracing then
        before_build(function (target)
            local available = table.wrap(target:get("defines"))
            local root = path.join(target:scriptdir(), "tracer", "backend")
            --[[
                Pack only one backend per generated header. Windows may enable
                Direct3D and CUDA together, with separate shader dependencies.
            ]]
            local function package_shaders(define, backend, stages)
                if not table.contains(available, define) then
                    return
                end
                local dir = path.join(target:autogendir(), "tracer", backend, "shader")
                local output = path.join(dir, "trace-sources.h")
                local sources = {}
                for _, stage in ipairs(stages) do
                    local source = io.readfile(path.join(root, backend, "shader", stage[1]))
                    local declaration = 'inline constexpr char ' .. stage[2] .. '[] = '
                    if target:is_plat("windows") and #source >= 15000 then
                        -- MSVC limits both individual and concatenated literals. Keep a
                        -- single null-terminated array without runtime concatenation.
                        local bytes = { "10," }
                        for i = 1, #source do
                            local byte = source:byte(i)
                            bytes[#bytes + 1] = tostring(byte < 128 and byte or byte - 256) ..
                                (i % 32 == 0 and ",\n" or ",")
                        end
                        table.insert(sources, declaration .. "{" .. table.concat(bytes) .. "0};\n")
                    else
                        table.insert(sources, declaration .. 'R"nxr_shader(\n' .. source .. ')nxr_shader";\n')
                    end
                end
                local content = "#pragma once\n\nnamespace XOS::Nerion::Detail {\n" ..
                    table.concat(sources, "\n") .. "}  // namespace XOS::Nerion::Detail\n"
                if not os.isfile(output) or io.readfile(output) ~= content then
                    os.mkdir(dir)
                    io.writefile(output, content)
                end
            end

            package_shaders("NXR_TRACER_HAS_METAL", "apple", {
                {"trace-compute.metal", "kMetalComputeSource"},
                {"trace-raytracing.metal", "kMetalRayTracingSource"},
                {"path-trace.metal", "kMetalPathSource"}
            })
            package_shaders("NXR_TRACER_HAS_CUDA", "cuda", {
                {"trace-compute.cu", "kCudaTraceSource"},
                {"path-trace.cu", "kCudaPathSource"}
            })
            package_shaders("NXR_TRACER_HAS_DIRECTX", "windows", {
                {"trace-compute.hlsl", "kDirectXTraceSource"},
                {"path-trace.hlsl", "kDirectXPathSource"}
            })
            if target:is_plat("windows") and table.contains(available, "NXR_HAS_D3D12") then
                -- Prefer offline DXIL. Keep the SM5 fallback for SDKs without dxc.
                import("lib.detect.find_tool")
                -- A Vulkan SDK dxc on PATH may emit unsigned DXIL. Prefer a paired
                -- Windows SDK compiler and validator when building on Windows.
                local compiler = os.getenv("NXR_DXC")
                if not compiler and os.host() == "windows" then
                    local kits = path.join(os.getenv("ProgramFiles(x86)") or "C:/Program Files (x86)",
                        "Windows Kits", "10", "bin", "*", os.arch(), "dxc.exe")
                    local candidates = os.files(kits)
                    table.sort(candidates)
                    for _, candidate in ipairs(candidates) do
                        if os.isfile(path.join(path.directory(candidate), "dxil.dll")) then
                            compiler = candidate
                        end
                    end
                end
                local dxc = compiler and {program = compiler} or find_tool("dxc")
                local input = path.join(root, "windows", "shader", "path-trace.hlsl")
                local dir = path.join(target:autogendir(), "tracer", "windows", "shader")
                local header = path.join(dir, "path-dxil.h")
                if dxc then
                    if not os.isfile(header) or os.mtime(input) > os.mtime(header) or
                        not os.isfile(header .. ".compiler") or io.readfile(header .. ".compiler") ~= dxc.program or
                        os.filesize(header) < 100 then
                        os.vrunv(dxc.program, {"-T", "cs_6_0", "-E", "main", "-Gis", "-no-warnings",
                            "-Fh", header .. ".tmp", "-Vn", "kTraceDxil", input})
                        os.mv(header .. ".tmp", header)
                        io.writefile(header .. ".compiler", dxc.program)
                    end
                elseif not os.isfile(header) or os.filesize(header) > 100 then
                    io.writefile(header, "#define NXR_TRACE_USE_DXBC 1\\n")
                end
            end
            package_shaders("NXR_TRACER_HAS_WEBGPU", "webassembly", {
                {"trace-compute.wgsl", "kWebGpuTraceShader"},
                {"path-trace.wgsl", "kWebGpuPathShader"}
            })
        end)
        add_files("tracer/*.cc")
        -- iPadOS and Wear OS use the iOS and Android ABIs respectively.
        local trace_os = (get_config("target_os") or ""):lower():gsub("[%s_/%-]", "")
        if system == "ios" and trace_os == "ipados" then
            add_defines("NXR_TRACER_IPADOS")
        elseif android_target and trace_os == "wearos" then
            add_defines("NXR_TRACER_WEAR_OS")
        end
        if wasm_target then
            add_files("tracer/backend/webassembly/trace-platform.cc")
            if not wasi_target then
                add_cxxflags("-fexceptions", {force = true})
                add_ldflags("-fexceptions", {force = true, public = true})
            end
            if not wasi_target and has_config("tracer_webgpu") then
                add_files("tracer/backend/webassembly/webgpu-tracer.cc")
                add_defines("NXR_TRACER_HAS_WEBGPU")
                add_ldflags("-sASYNCIFY", "-sASYNCIFY_STACK_SIZE=131072",
                    {force = true, public = true})
            end
        elseif platform.apple then
            add_files("tracer/backend/apple/trace-platform.cc")
        elseif platform.windows then
            add_files("tracer/backend/windows/trace-platform.cc")
        else
            add_files("tracer/backend/posix/trace-platform.cc")
        end
    else
        add_files("tracer/trace-support.cc", "tracer/disabled/*.cc")
    end
    for _, format in ipairs({"fbx", "obj", "gaussian"}) do
        if use[format] then
            add_files("asset/" .. format .. "/*.cc")
        end
    end
    if has_gltf then
        add_files("asset/gltf/*.cc")
        add_sysincludedirs("asset/gltf/vendor")
        if use.meshopt then
            add_files("asset/meshopt/*.cc")
        end
        if use.draco then
            -- Keep the bundled decoder symbols separate from any Draco library used by the host.
            add_files("asset/draco/vendor/draco/**.cc", "asset/draco/primitive.cc", {
                defines = "draco=XOS::Nerion::Detail::Draco",
                sysincludedirs = path.join(os.scriptdir(), "asset/draco/vendor")
            })
        end
    end
    if use.ktx2 then
        add_files("asset/ktx2/decode.cc", "asset/ktx2/vendor/transcoder/basisu_transcoder.cc",
            "asset/ktx2/vendor/zstd/zstddeclib.c")
    end
    if use.webp then
        add_files("asset/webp/decode.cc", "asset/webp/vendor/src/**.c")
        add_sysincludedirs("asset/webp/vendor")
    end
    if use.avif then
        add_files("asset/avif/decode.cc")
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
        local avif_compile = {
            defines = avif_defines,
            sysincludedirs = {path.join(avif_include, "libavif/include"),
                path.join(avif_include, "libavif/third_party/libyuv/include"),
                path.join(avif_include, "dav1d"), path.join(avif_include, "dav1d/include")}
        }
        add_files(avif_vendor .. "libavif/src/*.c", avif_vendor .. "libavif/third_party/libyuv/source/*.c",
            avif_vendor .. "dav1d/src/*.c", avif_vendor .. "dav1d/bitdepth/*.c", avif_compile)
        if windows_target then
            add_files(avif_vendor .. "dav1d/src/win32/thread.c", avif_compile)
        end
        -- The wrappers compile each template separately with 8-bit and 16-bit sample storage.
        remove_files(avif_vendor .. "dav1d/src/*_tmpl.c")
    end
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
    if has_jolt then
        add_defines("NXR_HAS_JOLT", {public = true})
        add_files("physics/physics-world.cc", "physics/rigid-body.cc")
        add_headerfiles("(physics/physics-world.h)",
            "(physics/ray-hit.h)", "(physics/rigid-body.h)", {prefixdir = "nerion"})
        if jolt_root and jolt_root ~= "" then
            -- Match the Release, single-precision CPU ABI of the xmake package.
            add_sysincludedirs(path.join(jolt_root, "include"))
            add_defines("JPH_NO_DEBUG", "JPH_PROFILE_ENABLED", "JPH_DEBUG_RENDERER",
                        "JPH_OBJECT_STREAM", "JPH_USE_CPU_COMPUTE", "JPH_OBJECT_LAYER_BITS=16")
            if is_plat("windows") then
                add_syslinks("advapi32", {public = true})
            elseif is_plat("linux", "macosx", "iphoneos", "bsd") then
                add_syslinks("pthread", {public = true})
            end
            add_linkdirs(path.join(jolt_root, "lib"), {public = true})
            add_links("Jolt", {public = true})
        else
            add_packages("joltphysics", {public = true})
        end
    end
    if has_skia then
        local skia_libdir = get_config("skia_libdir") or ""
        add_defines("NXR_HAS_SKIA", "SK_GANESH", {public = true})
        add_sysincludedirs(skia_root, {public = true})
        add_linkdirs(skia_libdir ~= "" and skia_libdir or path.join(skia_root, "lib"), {public = true})
        add_links(get_config("skia_libs"):split(","), {public = true})
        add_files("adapter/skia/*.cc")
        if windows_target then
            add_syslinks("dwrite", "gdi32", "ole32", "usp10", "uuid", {public = true})
        end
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
    --[[
        The public Scene and Environment headers expose GLM types. Applications
        depending only on Nerion must inherit the selected headers in either mode.
    ]]
    if glm_root and glm_root ~= "" then
        add_includedirs(path.join(glm_root, "include"), {public = true})
    else
        add_packages("glm", {public = true})
    end
    if stb_root and stb_root ~= "" then
        add_sysincludedirs(path.join(stb_root, "include"))
    else
        add_packages("stb")
    end
    if use.path_tracing and windows_target then
        add_defines("NXR_TRACER_HAS_DIRECTX", "NOMINMAX")
        add_files("tracer/backend/windows/directx-tracer.cc")
        add_syslinks("d3d11", "dxgi", {public = true})
    end
    local cuda_root = get_config("cuda_root") or ""
    if cuda_root == "" then
        cuda_root = os.getenv("CUDA_PATH") or os.getenv("CUDA_HOME") or ""
        if cuda_root == "" and is_plat("linux") and os.host() == "linux" then
            cuda_root = "/usr/local/cuda"
        end
    end
    local cuda_target = (windows_target and is_arch("x64", "x86_64")) or
        (is_plat("linux") and is_arch("x86_64", "x64", "aarch64", "arm64"))
    if use.path_tracing and cuda_target and cuda_root ~= "" and
        os.isfile(path.join(cuda_root, "include", "cuda.h")) and
        os.isfile(path.join(cuda_root, "include", "nvrtc.h")) then
        add_defines("NXR_TRACER_HAS_CUDA")
        add_files("tracer/backend/cuda/cuda-tracer.cc", "tracer/backend/cuda/cuda-nvrtc.cc")
        add_sysincludedirs(path.join(cuda_root, "include"))
        if is_plat("linux") then
            add_syslinks("dl", {public = true})
            local cpu_dir = is_arch("aarch64", "arm64") and "aarch64-linux" or "x86_64-linux"
            for _, dir in ipairs({
                path.join(cuda_root, "lib64"), path.join(cuda_root, "targets", cpu_dir, "lib")
            }) do
                if os.isdir(dir) then
                    add_rpathdirs(dir, {public = true})
                end
            end
        end
    end
    local oidn_root = get_config("oidn_root")
    if use.path_tracing and use.oidn and not wasm_target and oidn_root and oidn_root ~= "" then
        add_defines("NXR_TRACER_HAS_OIDN")
        add_sysincludedirs(path.join(oidn_root, "include"))
        add_linkdirs(path.join(oidn_root, "lib"), {public = true})
        add_links("OpenImageDenoise", {public = true})
        if is_plat("macosx", "linux") then
            add_rpathdirs(path.join(oidn_root, "lib"), {public = true})
        end
    end
    if use.path_tracing and apple_gpu_target and (not explicit_backends or use.metal) then
        add_files("tracer/backend/apple/metal-tracer.mm")
        add_defines("NXR_TRACER_HAS_METAL")
        add_mxflags("-fobjc-arc", {force = true})
        add_frameworks("Foundation", "Metal", {public = true})
    end
    if apple_gpu_target then
        add_files("platform/apple/surface.mm")
        add_defines("NXR_HAS_APPLE_LAYER")
        add_mxflags("-fobjc-arc", {force = true})
        add_frameworks("CoreFoundation", "Foundation", "QuartzCore", {public = true})
    end
    if windows_target and use.d3d12 then
        add_defines("NXR_HAS_D3D12", {public = true})
        add_files("adapter/backend/d3d12/*.cc", {defines = "_WIN32_WINNT=0x0A00"})
        add_syslinks("d3d12", "dxgi", "d3dcompiler", "dcomp", {public = true})
        if has_skia and has_config("skia_d3d12") then
            add_defines("NXR_HAS_D3D12_SKIA", "SK_DIRECT3D")
        end
    end
    if use.metal and apple_gpu_target then
        add_files("adapter/backend/metal/device.mm", "adapter/backend/metal/mesh-stream.mm")
        add_defines("NXR_HAS_METAL")
        add_frameworks("Metal", {public = true})
        if has_skia then
            add_defines("SK_METAL")
            add_files("adapter/backend/metal/skia-context.mm")
            add_frameworks("CoreGraphics", "CoreText", "ImageIO", "IOSurface", {public = true})
            if is_plat("macosx") then
                add_frameworks("AppKit", "OpenGL", {public = true})
            end
        end
    end
    if use.gles and gles_available and desktop_wsi then
        add_defines("NXR_DESKTOP_GLES_WSI")
        add_files("platform/linux/wayland-egl-window.cc")
    end
    if use.gles and gles_available then
        add_headerfiles("(adapter/backend/gles/angle-context.h)", {prefixdir = "nerion"})
        if has_angle_headers then
            add_includedirs(angle_headers)
        end
        add_defines("NXR_HAS_GLES", {public = true})
        add_files("adapter/backend/gles/*.cc")
        if windows_target then
            add_defines("NOMINMAX")
        end
        if is_plat("macosx") then
            add_files("adapter/backend/gles/macos/cgl-window-layer.mm")
            add_defines("NXR_HAS_CGL_WINDOW_LAYER")
            add_frameworks("CoreGraphics", {public = true})
        end
        if has_skia then
            add_defines("SK_GL")
            if windows_target then
                -- Ganesh's Windows GL interface imports wglGetProcAddress even for EGL hosts.
                add_syslinks("opengl32", {public = true})
            end
        else
            remove_files("adapter/backend/gles/skia-context.cc")
        end
        if native_eagl then
            add_defines("NXR_GLES_EAGL", {public = true})
            add_defines("GLES_SILENCE_DEPRECATION")
            add_files("adapter/backend/gles/ios/eagl-context.mm")
            add_frameworks("OpenGLES", {public = true})
        elseif gles_link == "system" then
            add_defines("NXR_GLES_LINKED")
            add_syslinks("EGL", (android_target or ohos_target) and "GLESv3" or "GLESv2", {public = true})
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
        if android_target or ohos_target or system == "linux" or system == "solaris" then
            add_syslinks("dl", {public = true})
        end
    end
    -- Never borrow a build host's loader when the target uses its own system SDK.
    local sdk = is_plat(os.host()) and (os.getenv("VULKAN_SDK") or "") or ""
    local headers = get_config("vulkan_headers") or ""
    local library = get_config("vulkan_libdir") or ""
    if headers == "" and sdk ~= "" then
        headers = path.join(sdk, windows_target and "Include" or "include")
    end
    if library == "" and sdk ~= "" then
        library = path.join(sdk, windows_target and "Lib" or "lib")
    end
    local vulkan_option = get_config("vulkan")
    local sdk_available = headers ~= "" and
        os.isfile(path.join(headers, "vulkan", "vulkan.h")) and (windows_target or (library ~= "" and
        (os.isfile(path.join(library, "libvulkan.dylib")) or
         os.isfile(path.join(library, "libvulkan.so")))))
    local raster_vulkan = raster_target and use.vulkan and
        (explicit_backends or vulkan_option == true or vulkan_option == "y" or
         (vulkan_option == "detect" and sdk_available))
    local trace_vulkan_option = get_config("tracer_vulkan")
    local trace_headers = headers
    if trace_headers == "" then
        trace_headers = get_config("nerion_system_vulkan_headers") or ""
    end
    local trace_vulkan = use.path_tracing and not wasm_target and (not explicit_backends or use.vulkan) and
        trace_vulkan_option ~= false and trace_vulkan_option ~= "n" and
        (trace_vulkan_option == true or trace_vulkan_option == "y" or raster_vulkan or
         os.isfile(path.join(trace_headers, "vulkan", "vulkan.h")) or android_target)
    if trace_vulkan or raster_vulkan then
        -- GCC's standard C++ wrappers use include_next to reach the compiler's system headers.
        if headers ~= "" and not (is_plat(os.host()) and headers == "/usr/include") then
            add_sysincludedirs(headers)
        end
        if library ~= "" then
            if raster_vulkan then
                add_linkdirs(library, {public = true})
            end
            if is_plat("macosx", "linux") then
                add_rpathdirs(library, {public = true})
            end
        end
    end
    if trace_vulkan then
        if trace_headers ~= "" and trace_headers ~= headers and
            not (is_plat(os.host()) and trace_headers == "/usr/include") then
            add_sysincludedirs(trace_headers)
        end
        add_defines("NXR_TRACER_HAS_VULKAN")
        add_files("tracer/backend/vulkan/vulkan-tracer.cc", "tracer/backend/vulkan/vulkan-trace-buffer.cc",
            "tracer/backend/vulkan/vulkan-trace-api.cc")
        if android_target or ohos_target or system == "linux" or system == "solaris" then
            add_syslinks("dl", {public = true})
        end
    end
    if raster_vulkan then
        add_defines("NXR_HAS_VULKAN", {public = true})
        add_files("adapter/backend/vulkan/*.cc")
        if has_skia then
            add_defines("SK_VULKAN")
        else
            remove_files("adapter/backend/vulkan/skia-context.cc")
        end
        if apple_gpu_target then
            add_files("platform/apple/vulkan-surface.cc")
            add_defines("VK_USE_PLATFORM_METAL_EXT")
        elseif windows_target then
            add_files("platform/windows/vulkan-surface.cc", "platform/windows/vulkan-loader.cc",
                      "platform/windows/vulkan-composition.cc")
            add_syslinks("d3d11", "dxgi", "dcomp", "user32", {public = true})
            add_defines("NOMINMAX")
        elseif ohos_target then
            add_files("platform/ohos/vulkan-surface.cc")
            add_defines("VK_USE_PLATFORM_OHOS")
        elseif android_target then
            add_files("platform/android/vulkan-surface.cc")
            add_defines("VK_USE_PLATFORM_ANDROID_KHR")
        elseif desktop_wsi then
            add_files("platform/linux/vulkan-surface.cc")
            add_defines("NXR_DESKTOP_VULKAN_WSI")
        else
            add_files("platform/headless/vulkan-surface.cc")
        end
        if not windows_target then
            add_links("vulkan", {public = true})
        end
    end
target_end()

if standalone then
    includes("../../benchmark/xmake.lua")
end
