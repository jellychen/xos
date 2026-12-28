local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("nerion-render")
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

rule("xos.nerion-render.dependencies")
    before_build(function (target)
        -- The first top-level source can save its dependency file before any subdirectory exists.
        os.mkdir(target:dependir())
    end)
rule_end()

if standalone then
    includes("../../common/xmake.lua")
end

includes("xmake.config.lua")
local use = NXR_RENDER_FEATURES
-- A build directory can select a subset without rewriting the project defaults.
for _, feature in ipairs({"realtime", "path_tracing"}) do
    local name = "nerion_" .. feature
    option(name)
        set_default("auto")
        set_values("auto", "y", "n")
        set_showmenu(true)
        set_description("Override " .. feature .. " in nerion-render/xmake.config.lua")
    option_end()
    local value = get_config(name)
    if value ~= nil and value ~= "auto" then
        use[feature] = value == true or value == "y"
    end
end
local realtime = use.realtime
local tracing = use.path_tracing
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
            selection_error = backend .. " is disabled in nerion-render/xmake.config.lua"
            break
        end
        requested[backend] = true
    end
    for _, backend in ipairs({"metal", "gles", "vulkan", "d3d12"}) do
        use[backend] = use[backend] and requested[backend] == true
    end
end
local dawn_root = get_config("dawn_root")
local dawn_build = get_config("dawn_build")
local native_webgpu = not wasm_target and dawn_root and dawn_root ~= "" and
    (realtime or (tracing and has_config("tracer_webgpu")))
local browser_webgpu = wasm_target and not wasi_target
local has_gltf = use.gltf or use.glb
local tbb_root = get_config("tbb_root")
local nerion_parallel = use.parallel and has_config("nerion_parallel") and not wasm_target
local glm_root = get_config("glm_root")
local stb_root = get_config("stb_root")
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
target("nerion-render")
    add_rules("xos.nerion-render.dependencies")
    add_files("system-support.cc", "shader/*.cc", "svm/*.cc", "svm/nodes/*.cc", "svm/forward/*.cc")
    add_headerfiles("(svm/program.h)", "(svm/view-response.h)", "(svm/bake-cache.h)",
        "(svm/baked-map.h)", "(svm/light-path-state.h)", "(svm/shading-point.h)", "(svm/object-field.h)",
        "(shader/shader-graph.h)", "(shader/shader-input.h)", "(shader/scatter-phase.h)", "(shader/geometry-outputs.h)",
        "(shader/vertex-color-outputs.h)", "(shader/object-info-outputs.h)", "(shader/shader-node.h)",
        "(shader/attribute-outputs.h)", "(shader/ambient-occlusion-outputs.h)",
        "(shader/raycast-outputs.h)",
        "(shader/node-kind.h)", "(shader/ramp-stop.h)", "(shader/curve-mapping.h)",
        {prefixdir = "nerion-render"})
    if is_plat("wasm") then
        add_cxxflags("-fexceptions", {force = true})
    end
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_languages("c11", "cxx20")
    add_deps("common")
    if not standalone and not has_config("nerion_render_only") then
        set_default(false)
    end
    if android_target then
        -- The host links this archive into a JNI or NativeActivity shared library.
        add_cxflags("-fPIC")
        if realtime then
            add_files("platform/android/surface.cc")
            add_headerfiles("(platform/android/surface.h)", {prefixdir = "nerion-render"})
            add_syslinks("android", {public = true})
        end
    end
    if ohos_target then
        add_defines("NXR_RENDER_PLATFORM_OHOS", "OHOS_PLATFORM")
    end
    add_installfiles("postprocess/pass/smaa-license.txt", "postprocess/pass/three-license.txt",
        "adapter/rect-area-ltc-license.txt", "tracer/sheen-data-license.txt",
        "asset/gltf/cgltf-license.txt", "asset/meshopt/meshoptimizer-license.txt",
        {prefixdir = "share/nerion-render/licenses"})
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
        "(scene/material/*.h)", "(scene/ibl/environment.h)", "(scene/ibl/world-lighting.h)",
        "(scene/ibl/environment-box.h)", "(scene/ibl/environment-lobe.h)",
        "(scene/render-quality.h)", "(scene/ibl/panorama-rotation.h)",
        "(scene/material-attributes.h)", "(scene/object-3d.h)", "(scene/object-transform.h)",
        "(scene/object-outline.h)",
        "(scene/light/*.h)", "(scene/camera/*.h)", "(scene/scene.h)", "(scene/scene-bounds.h)",
        "(scene/clipping-plane.h)",
        "(scene/texture-color-space.h)", "(scene/texture-coordinates.h)",
        "(scene/texture-sampling.h)",
        "(scene/texture.h)",
        "(scene/fog/*.h)",
        "(scene/cube-texture.h)",
        "(scene/cube-render-target.h)",
        "(scene/vertex.h)", "(scene/extrude-options.h)", {prefixdir = "nerion-render"})
    for _, feature in ipairs({"realtime", "path_tracing", "gltf", "glb", "fbx", "obj", "gaussian", "draco", "meshopt",
        "webp", "avif", "ktx2"}) do
        if not use[feature] then
            add_defines("NXR_RENDER_DISABLE_" .. feature:upper(), {public = true})
        end
    end
    if realtime and not wasm_target then
        add_files("viewport-renderer.cc")
    end
    if realtime then
        add_files("isolated.cc", "compositor/*.cc", "adapter/*.cc")
    end
    add_files("core/spatial/*.cc", "platform/*.cc", "scene/*.cc", "view/*.cc",
        "asset/geometry/*.cc", "asset/image/*.cc", "asset/model/*.cc",
        "utils/*.cc", "animation/*.cc", "scene/ibl/*.cc",
        "scene/camera/*.cc", "scene/light/*.cc", "scene/primitive/*.cc", "scene/query/*.cc",
        "scene/material/*.cc", "scene/helper/*.cc", "renderable/*.cc")
    on_load(function (target)
        -- Resolve the same runtime search path for package and explicit SDK builds.
        if nerion_parallel and (not tbb_root or tbb_root == "") and
           not target:is_plat("windows", "mingw") then
            local package = target:pkg("tbb")
            if package and package:enabled() then
                target:add("rpathdirs", path.join(package:get("installdir"), "lib"),
                           {interface = true})
            end
        end
        if selection_error then
            raise("%s", selection_error)
        end
        if realtime and explicit_backends then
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
        -- Generated sources follow the owner of each program, including single-mode builds.
        target:add("includedirs", path.join(target:autogendir(), "svm"))
        if realtime then
            target:add("includedirs", path.join(target:autogendir(), "adapter"))
        end
        if tracing then
            target:add("includedirs", path.join(target:autogendir(), "tracer"))
        end
    end)
    before_build(function (target)
        local catalog = path.join(target:scriptdir(), "shader", "node-catalog.json")
        local header = path.join(target:autogendir(), "svm", "node-catalog.inc")
        local contents = 'R"nxr(' .. io.readfile(catalog) .. ')nxr"'
        if not os.isfile(header) or io.readfile(header) ~= contents then
            os.mkdir(path.directory(header))
            io.writefile(header, contents)
        end
        local available = table.wrap(target:get("defines"))
        if table.contains(available, "NXR_RENDER_HAS_WEBGPU") or table.contains(available, "NXR_RENDER_HAS_DAWN") then
            local shader = path.join(target:scriptdir(), "adapter/backend/webgpu/shader/forward.wgsl")
            local forward = path.join(target:autogendir(), "adapter", "webgpu-forward.inc")
            local code = 'R"nxr(' .. io.readfile(shader) .. ')nxr"'
            if not os.isfile(forward) or io.readfile(forward) ~= code then
                os.mkdir(path.directory(forward))
                io.writefile(forward, code)
            end
        end
        -- Generate SPIR-V into the target cache, never into the checkout. Each generator
        -- reads only its own shader directory and the CPU uniform limits for that pipeline.
        local function compile_vulkan(define, layer, generators)
            if not table.contains(available, define) then
                return
            end
            import("core.project.depend")
            import("lib.detect.find_tool")
            local tool = find_tool("glslangValidator") or find_tool("glslang")
            local compiler = os.getenv("GLSLANG_VALIDATOR") or (tool and tool.program)
            if not compiler then
                raise("Vulkan needs glslangValidator from the Vulkan SDK or GLSLANG_VALIDATOR")
            end
            local directory = path.join(target:scriptdir(), layer, "backend/vulkan/shader")
            local destination = path.join(target:autogendir(), layer, layer .. "-vulkan")
            local inputs = os.files(path.join(directory, "**"))
            if layer == "adapter" then
                table.insert(inputs, path.join(target:scriptdir(), "adapter/scene-lighting.h"))
                table.insert(inputs, path.join(target:scriptdir(), "adapter/shadow-uniforms.h"))
            end
            table.insert(inputs, path.join(target:scriptdir(), "xmake.lua"))
            depend.on_changed(function ()
                for _, generator in ipairs(generators) do
                    local arguments = {path.join(directory, generator), "--output", destination,
                        "--compiler", compiler}
                    if generator == "generate-lit-spirv.py" then
                        table.join2(arguments, {"--jobs", "4"})
                    end
                    os.vrunv("python3", arguments)
                end
            end, {dependfile = path.join(destination, "shaders.d"), files = inputs,
                  values = {compiler}, changed = target:is_rebuilt()})
        end
        compile_vulkan("NXR_RENDER_HAS_VULKAN", "adapter",
            {"generate-lit-spirv.py", "generate-capture-prefilter.py"})
        compile_vulkan("NXR_RENDER_TRACER_HAS_VULKAN", "tracer", {"generate-vulkan-shaders.py"})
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
                -- Large HLSL kernels exceed MSVC's limit even after concatenating
                -- adjacent literals. Preserve a null-terminated array and its size.
                if target:is_plat("windows", "mingw") and #source > 16000 then
                    local rows = {'inline constexpr char ' .. stage[2] .. '[] = {'}
                    for offset = 1, #source, 32 do
                        local bytes = {source:byte(offset, offset + 31)}
                        table.insert(rows, table.concat(bytes, ",") .. ",")
                    end
                    table.insert(rows, '0};\n')
                    table.insert(sources, table.concat(rows, "\n"))
                else
                    table.insert(sources, 'inline constexpr char ' .. stage[2] ..
                        '[] = R"nxr_shader(\n' .. source .. ')nxr_shader";\n')
                end
            end
            local content = "#pragma once\n\nnamespace XOS::Nerion::Detail {\n" ..
                table.concat(sources, "\n") .. "}  // namespace XOS::Nerion::Detail\n"
            if not os.isfile(output) or io.readfile(output) ~= content then
                os.mkdir(dir)
                io.writefile(output, content)
            end
        end

        package_shaders("NXR_RENDER_TRACER_HAS_METAL", "apple", {
            {"trace-compute.metal", "kMetalComputeSource"},
            {"trace-raytracing.metal", "kMetalRayTracingSource"},
            {"path-trace.metal", "kMetalPathSource"}
        })
        package_shaders("NXR_RENDER_TRACER_HAS_CUDA", "cuda", {
            {"trace-compute.cu", "kCudaTraceSource"},
            {"path-trace.cu", "kCudaPathSource"}
        })
        package_shaders("NXR_RENDER_TRACER_HAS_DIRECTX", "windows", {
            {"trace-compute.hlsl", "kDirectXTraceSource"},
            {"path-trace.hlsl", "kDirectXPathSource"}
        })
        package_shaders("NXR_RENDER_TRACER_HAS_WEBGPU", "webassembly", {
            {"trace-compute.wgsl", "kWebGpuTraceShader"},
            {"path-trace.wgsl", "kWebGpuPathShader"}
        })
    end)
    if native_webgpu then
        -- Only this opt-in backend needs Dawn headers. Propagate linkage to static consumers.
        add_sysincludedirs(path.join(dawn_root, "include"))
        if dawn_build and dawn_build ~= "" then
            add_defines("NXR_RENDER_DAWN_COMBINED")
            add_sysincludedirs(path.join(dawn_build, "gen/include"))
            add_linkdirs(dawn_build, {public = true})
            add_links("dawn_combined", {public = true})
        else
            add_linkdirs(path.join(dawn_root, "lib"), {public = true})
            add_links("webgpu_dawn", {public = true})
        end
        if apple_gpu_target then
            add_frameworks("Foundation", "Metal", "QuartzCore", "IOKit", "IOSurface", "CoreGraphics", "CoreFoundation", {public = true})
        elseif is_plat("linux") then
            add_syslinks("dl", "pthread", {public = true})
        end
        add_files("platform/webgpu/dawn-context.cc")
        if realtime then
            add_defines("NXR_RENDER_HAS_DAWN", {public = true})
            add_files("adapter/backend/webgpu/*.cc")
            add_headerfiles("(adapter/backend/webgpu/webgpu-renderer.h)", {prefixdir = "nerion-render"})
        end
        if tracing and has_config("tracer_webgpu") then
            add_defines("NXR_RENDER_TRACER_HAS_WEBGPU", "NXR_RENDER_TRACER_HAS_DAWN")
            add_files("tracer/backend/webassembly/dawn-tracer.cc")
        end
    end
    if tracing then
        add_files("renderer.cc", "tracer/*.cc")
    end
    if tracing or (realtime and (native_webgpu or browser_webgpu)) then
        add_files("scene/capture/*.cc")
    end
    -- iPadOS and Wear OS use the iOS and Android ABIs respectively.
    local trace_os = (get_config("target_os") or ""):lower():gsub("[%s_/%-]", "")
    if tracing and system == "ios" and trace_os == "ipados" then
        add_defines("NXR_RENDER_TRACER_IPADOS")
    elseif tracing and android_target and trace_os == "wearos" then
        add_defines("NXR_RENDER_TRACER_WEAR_OS")
    end
    if wasm_target then
        if tracing then
            add_files("tracer/backend/webassembly/trace-platform.cc")
        end
        if not wasi_target then
            add_cxxflags("-fexceptions", {force = true})
            add_ldflags("-fexceptions", {force = true, public = true})
        end
        if browser_webgpu and realtime then
            add_files("adapter/backend/webgpu/webgpu-renderer.cc")
            add_headerfiles("(adapter/backend/webgpu/webgpu-renderer.h)", {prefixdir = "nerion-render"})
            add_defines("NXR_RENDER_HAS_WEBGPU", {public = true})
        end
        if browser_webgpu and tracing and has_config("tracer_webgpu") then
            add_files("tracer/backend/webassembly/webgpu-tracer.cc")
            add_defines("NXR_RENDER_TRACER_HAS_WEBGPU")
        end
        if browser_webgpu and (realtime or (tracing and has_config("tracer_webgpu"))) then
            add_ldflags("-sASYNCIFY", "-sASYNCIFY_STACK_SIZE=131072",
                {force = true, public = true})
        end
    elseif tracing and platform.apple then
        add_files("tracer/backend/apple/trace-platform.cc")
    elseif tracing and platform.windows then
        add_files("tracer/backend/windows/trace-platform.cc")
    elseif tracing then
        add_files("tracer/backend/posix/trace-platform.cc")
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
        "(postprocess/post-graph.h)", "(postprocess/color-lut.h)", "(postprocess/halftone-options.h)",
        "(postprocess/unreal-bloom-options.h)",
        "(postprocess/ssaa-options.h)",
        "(postprocess/render-pixelated-options.h)",
        "(postprocess/outline-options.h)",
        "(postprocess/taa-options.h)",
        "(postprocess/screen-space-reflection-options.h)",
        "(postprocess/screen-space-indirect-light-options.h)",
        "(postprocess/screen-space-ambient-occlusion-options.h)",
        "(scene/skin.h)", "(scene/skin-vertex.h)", {prefixdir = "nerion-render"})
    -- Scene edits and LUT graphs work without a raster device. Only a real-time
    -- submission can schedule the frame passes or allocate their scratch targets.
    add_files("postprocess/*.cc")
    if realtime then
        add_files("postprocess/pass/*.cc")
    else
        remove_files("postprocess/stack.cc")
    end
    add_files("physics/collider.cc", "physics/rigid-body-options.cc")
    add_headerfiles("(physics/collider.h)", "(physics/physics-body-properties.h)",
        "(physics/rigid-body-options.h)", "(physics/world-options.h)", {prefixdir = "nerion-render"})
    if nerion_parallel then
        add_defines("NXR_RENDER_NERION_PARALLEL")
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
    if windows_target and (realtime or tracing) then
        add_defines("NOMINMAX")
    end
    if tracing and windows_target then
        add_defines("NXR_RENDER_TRACER_HAS_DIRECTX")
        add_files("tracer/backend/windows/directx-tracer.cc")
        add_defines("NXR_RENDER_TRACER_HAS_D3D12")
        add_files("tracer/backend/windows/d3d12-*.cc", {defines = "_WIN32_WINNT=0x0A00"})
        add_syslinks("d3d12", {public = true})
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
    if tracing and cuda_target and cuda_root ~= "" and
        os.isfile(path.join(cuda_root, "include", "cuda.h")) and
        os.isfile(path.join(cuda_root, "include", "nvrtc.h")) then
        add_defines("NXR_RENDER_TRACER_HAS_CUDA")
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
    if tracing and use.oidn and not wasm_target and oidn_root and oidn_root ~= "" then
        add_defines("NXR_RENDER_TRACER_HAS_OIDN")
        add_sysincludedirs(path.join(oidn_root, "include"))
        add_linkdirs(path.join(oidn_root, "lib"), {public = true})
        add_links("OpenImageDenoise", {public = true})
        if is_plat("macosx", "linux") then
            add_rpathdirs(path.join(oidn_root, "lib"), {public = true})
        end
    end
    if tracing and apple_gpu_target and (not explicit_backends or use.metal) then
        add_files("tracer/backend/apple/metal-tracer.mm")
        add_defines("NXR_RENDER_TRACER_HAS_METAL")
        add_mxflags("-fobjc-arc", {force = true})
        add_frameworks("Foundation", "Metal", {public = true})
    end
    if realtime and apple_gpu_target then
        add_files("platform/apple/surface.mm")
        add_defines("NXR_RENDER_HAS_APPLE_LAYER")
        add_mxflags("-fobjc-arc", {force = true})
        add_frameworks("CoreFoundation", "Foundation", "QuartzCore", {public = true})
    end
    if realtime and windows_target and use.d3d12 then
        add_defines("NXR_RENDER_HAS_D3D12", {public = true})
        add_files("adapter/backend/d3d12/*.cc", {defines = "_WIN32_WINNT=0x0A00"})
        add_syslinks("d3d12", "dxgi", "d3dcompiler", "dcomp", {public = true})
    end
    if realtime and use.metal and apple_gpu_target then
        add_files("adapter/backend/metal/shader/program-emitter.cc", "adapter/backend/metal/device.mm", "adapter/backend/metal/mesh-stream.mm")
        add_defines("NXR_RENDER_HAS_METAL")
        add_frameworks("Metal", {public = true})
    end
    if realtime and use.gles and gles_available and desktop_wsi then
        add_defines("NXR_RENDER_DESKTOP_GLES_WSI")
        add_files("adapter/backend/gles/linux/wayland-egl-window.cc")
    end
    if realtime and use.gles and gles_available then
        add_headerfiles("(adapter/backend/gles/angle-context.h)", {prefixdir = "nerion-render"})
        if has_angle_headers then
            add_includedirs(angle_headers)
        end
        add_defines("NXR_RENDER_HAS_GLES", {public = true})
        add_files("adapter/backend/gles/*.cc")
        if is_plat("macosx") then
            add_files("adapter/backend/gles/macos/cgl-window-layer.mm")
            add_defines("NXR_RENDER_HAS_CGL_WINDOW_LAYER")
            add_frameworks("CoreGraphics", {public = true})
        end
        if native_eagl then
            add_defines("NXR_RENDER_GLES_EAGL", {public = true})
            add_defines("GLES_SILENCE_DEPRECATION")
            add_files("adapter/backend/gles/ios/eagl-context.mm")
            add_frameworks("OpenGLES", {public = true})
        elseif gles_link == "system" then
            add_defines("NXR_RENDER_GLES_LINKED")
            add_syslinks("EGL", (android_target or ohos_target) and "GLESv3" or "GLESv2", {public = true})
        elseif gles_link == "angle" then
            add_defines("NXR_RENDER_GLES_LINKED", "NXR_RENDER_GLES_LINKED_ANGLE", "KHRONOS_STATIC")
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
    -- A standalone MoltenVK distribution exports Vulkan directly without a loader or ICD.
    -- Prefer the SDK loader when both are installed so applications keep their configured layers.
    local direct_moltenvk = apple_gpu_target and library ~= "" and
        not os.isfile(path.join(library, "libvulkan.dylib")) and
        os.isfile(path.join(library, "libMoltenVK.dylib"))
    local vulkan_option = get_config("vulkan")
    local sdk_available = headers ~= "" and
        os.isfile(path.join(headers, "vulkan", "vulkan.h")) and (windows_target or direct_moltenvk or (library ~= "" and
        (os.isfile(path.join(library, "libvulkan.dylib")) or
         os.isfile(path.join(library, "libvulkan.so")))))
    local raster_vulkan = realtime and raster_target and use.vulkan and
        (explicit_backends or vulkan_option == true or vulkan_option == "y" or
         (vulkan_option == "detect" and sdk_available))
    local trace_vulkan_option = get_config("tracer_vulkan")
    local trace_headers = headers
    if trace_headers == "" then
        trace_headers = get_config("nerion_system_vulkan_headers") or ""
    end
    local trace_vulkan = tracing and not wasm_target and (not explicit_backends or use.vulkan) and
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
        if direct_moltenvk then
            add_defines("NXR_RENDER_TRACER_MOLTENVK")
        end
        add_defines("NXR_RENDER_TRACER_HAS_VULKAN")
        add_files("tracer/backend/vulkan/vulkan-tracer.cc", "tracer/backend/vulkan/vulkan-trace-buffer.cc",
            "tracer/backend/vulkan/vulkan-trace-api.cc")
        if android_target or ohos_target or system == "linux" or system == "solaris" then
            add_syslinks("dl", {public = true})
        end
    end
    if raster_vulkan then
        add_defines("NXR_RENDER_HAS_VULKAN", {public = true})
        add_files("adapter/backend/vulkan/*.cc")
        if apple_gpu_target then
            add_files("adapter/backend/vulkan/apple/vulkan-surface.cc")
            add_defines("VK_USE_PLATFORM_METAL_EXT")
        elseif windows_target then
            add_files("adapter/backend/vulkan/windows/vulkan-surface.cc", "adapter/backend/vulkan/windows/vulkan-loader.cc")
            add_defines("NOMINMAX")
        elseif ohos_target then
            add_files("adapter/backend/vulkan/ohos/vulkan-surface.cc")
            add_defines("VK_USE_PLATFORM_OHOS")
        elseif android_target then
            add_files("adapter/backend/vulkan/android/vulkan-surface.cc")
            add_defines("VK_USE_PLATFORM_ANDROID_KHR")
        elseif desktop_wsi then
            add_files("adapter/backend/vulkan/linux/vulkan-surface.cc")
            add_defines("NXR_RENDER_DESKTOP_VULKAN_WSI")
        else
            add_files("adapter/backend/vulkan/headless/vulkan-surface.cc")
        end
        if not windows_target then
            add_links(direct_moltenvk and "MoltenVK" or "vulkan", {public = true})
        end
    end
target_end()

if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/nerion-render/xmake.lua")) then
    includes("../../benchmark/nerion-render/xmake.lua")
end
