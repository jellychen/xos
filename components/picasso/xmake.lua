local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("xos_picasso")
    set_xmakever("3.0.0")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Target OS of a generic cross compiler")
    option_end()
end

-- Register options on every configuration pass, including direct library consumers.
includes("options.lua")
includes("xpu/options.lua")

-- The SDK and the application OS can differ, for example on iPadOS and Wear OS.
-- Prefer the cross target over the host when a toolchain supplies both.
local backend = get_config("picasso_backend") or "detect"
local target_os = (get_config("target_os") or ""):lower():gsub("[%s_/%-]", "")
local wasi_toolchain = is_plat("wasi") or (is_plat("wasm", "cross") and
    (target_os == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))
if backend == "detect" then
    local target = get_config("plat") or os.host()
    if wasi_toolchain then
        target = "wasi"
    elseif is_plat("cross", "wasm", "bsd") and target_os ~= "" then
        target = target_os
    elseif (is_plat("android") and target_os == "wearos") or
           (is_plat("iphoneos") and target_os == "ipados") then
        target = target_os
    end
    local aliases = {
        macosx = "macos", iphoneos = "ios", appletvos = "tvos", applexros = "visionos",
        xros = "visionos", mingw = "windows", msys = "cygwin", harmony = "harmonyos",
        ohos = "openharmony", sunos = "solaris", illumos = "solaris", dragonflybsd = "dragonfly",
        iphonesimulator = "ios", watchsimulator = "watchos", appletvsimulator = "tvos",
        xrsimulator = "visionos", harmonyosopenharmony = "harmonyos",
        wasm = "emscripten", web = "emscripten", cross = "generic"
    }
    backend = aliases[target] or target
end

-- Load only known OS profiles. Shared protocols keep one implementation and public header.
if not table.contains(XOS_PICASSO_TARGETS, backend) then
    backend = "generic"
end
includes("platform/profiles.lua")
local profile = XOS_PICASSO_PROFILES[backend]

local function enabled_by_default(name, default)
    local value = get_config(name)
    if value == nil or value == "auto" then
        return default
    end
    return value == true or value == "y"
end

local apple = profile.apple
local wasi = wasi_toolchain or profile.wasi
local exceptions = has_config("picasso_exceptions") and not wasi
local optimized = has_config("picasso_optimizations")
local workers = optimized and has_config("picasso_threads")
local coverage_cache = optimized and has_config("picasso_coverage_cache")
local stb_include = get_config("picasso_stb_include")
local use_stb_package = has_config("picasso_image_load") and (not stb_include or stb_include == "")
if use_stb_package then
    add_requires("stb")
end

local glm_include = get_config("picasso_glm_include")
local use_glm_package = has_config("picasso_glm") and (not glm_include or glm_include == "")
if use_glm_package then
    add_requires("glm 1.0.3", {configs = {header_only = true}})
end

XOS_PICASSO_XPU.enabled = exceptions and XOS_PICASSO_XPU.available

target("picasso")
    set_kind("static")
    set_basename("xos_picasso")
    add_installfiles("geometry/boolean/LICENSE", {prefixdir = "share/licenses/picasso/boolean"})
    add_files("geometry/boolean/*.cc", "geometry/boolean/curve/*.cc",
        "geometry/boolean/graph/*.cc", "geometry/boolean/intersection/*.cc",
        {cxflags = is_plat("windows") and {"/fp:precise"} or {"-ffp-contract=off"}})
    -- Edge subdivision must round intermediate controls before quantizing the scan grid.
    add_files("geometry/binary-rasterizer.cc", "geometry/curve-clip.cc", "geometry/curve-contact.cc", "geometry/curve-operation.cc",
        {cxflags = is_plat("windows") and {"/fp:precise"} or {"-ffp-contract=off"}})
    if has_config("picasso_xpu_only") and not XOS_PICASSO_XPU.enabled then
        on_load(function ()
            raise("Picasso XPU requires --picasso_xpu=y, exceptions and a compatible target SDK")
        end)
    end
    if XOS_PICASSO_XPU.enabled then
        local include = get_config("picasso_xpu_include") or ""
        local libdir = get_config("picasso_xpu_libdir") or ""

        add_defines("XOS_PICASSO_HAS_XPU", {public = true})
        add_installfiles("xpu/core/LICENSE", {prefixdir = "share/licenses/picasso/xpu"})
        add_headerfiles("(xpu/picasso-xpu.h)", "(xpu/backend/host-context.h)",
            "(xpu/backend/unsupported-operation.h)", "(xpu/backend/backend.h)",
            {prefixdir = "components/picasso"})
        add_files("xpu/core/renderer.cc", "xpu/core/feather.cc", "xpu/platform/device.cc")
        add_files("xpu/core/triangulator.cc", "xpu/core/feather-triangulator.cc",
            {cxflags = is_plat("windows") and {"/fp:precise"} or {"-ffp-contract=off"}})
        if include ~= "" then
            add_sysincludedirs(include)
        end
        if libdir ~= "" then
            add_linkdirs(libdir, {public = true})
        end
        if XOS_PICASSO_XPU.metal then
            add_defines("XOS_XPU_METAL")
            add_files("xpu/backend/metal/metal-device.mm", "xpu/backend/metal/metal-layer.mm", "xpu/platform/metal-context.mm", {mxxflags = {"-fobjc-arc", "-std=c++20"}})
            add_frameworks("Foundation", "Metal", {public = true})
        end
        if XOS_PICASSO_XPU.d3d12 then
            add_defines("XOS_XPU_D3D12", "NOMINMAX")
            add_files("xpu/backend/d3d12/*.cc", "xpu/platform/d3d12-context.cc")
            add_syslinks("dxgi", "d3d12", "d3dcompiler", {public = true})
        end
        if XOS_PICASSO_XPU.gles then
            add_defines("XOS_XPU_GLES")
            add_files("xpu/backend/gles/*.cc")
            if has_config("picasso_xpu_gles_link") then
                add_defines("XOS_XPU_LINK_GLES")
                if is_plat("iphoneos", "appletvos") then
                    add_frameworks("OpenGLES", {public = true})
                else
                    add_syslinks("GLESv2", {public = true})
                end
            end
        end
        if XOS_PICASSO_XPU.vulkan then
            add_defines("XOS_XPU_VULKAN")
            add_files("xpu/backend/vulkan/*.cc", "xpu/platform/vulkan-context.cc")
            add_syslinks(is_plat("windows") and "vulkan-1" or "vulkan", {public = true})
        end
    end
    set_languages("cxx20")
    set_exceptions(exceptions and "cxx" or "no-cxx")
    add_defines('XOS_PICASSO_TARGET_NAME="' .. backend .. '"')
    if backend == "bsd" then
        add_defines("XOS_PICASSO_BSD_TARGET")
    end
    add_includedirs("../..", {public = true})
    add_files("platform/platform.cc", "core/canvas.cc", "core/canvas-recorder.cc", "core/canvas-picture.cc", "core/canvas-region.cc", "core/canvas-layer.cc", "core/composite.cc", "core/blend-color.cc", "core/framebuffer-surface.cc", "core/failure.cc", "core/gradient.cc", "core/paint.cc", "core/rasterizer.cc",
        "images/image.cc", "images/image-sampler.cc", "images/pixel-import.cc",
        "images/pixel-buffer.cc", "images/pixel-export.cc", "images/png.cc",
        "effect/image-effects.cc", "effect/color-filter.cc", "effect/drop-shadow.cc", "opt/grayscale.cc", "opt/fill.cc", "opt/rgb565.cc", "opt/transpose.cc", "opt/invert.cc", "opt/saturation.cc", "effect/gaussian-blur.cc", "effect/layer-blur.cc", "effect/cached-blur.cc",
        "geometry/affine.cc", "geometry/coverage.cc", "geometry/flatten.cc", "geometry/gradient-geometry.cc",
        "geometry/path.cc", "geometry/region.cc", "geometry/pixel-rect.cc", "geometry/path-bounds.cc", "geometry/path-query.cc", "geometry/path-geometry.cc", "geometry/monotone-intersection.cc", "geometry/path-operation.cc", "geometry/path-subdivision.cc", "geometry/raster-bounds.cc", "geometry/rasterize.cc", "geometry/stroke.cc")
    add_headerfiles("(picasso.h)", "(core/canvas-recorder.h)", "(core/canvas-picture.h)", "(platform/platform.h)", "(images/image.h)", "(images/image-snapshot.h)", "(images/image-filter.h)", "(images/pixel-buffer.h)", "(images/subpixel-order.h)",
        "(effect/image-effects.h)", "(effect/color-filter.h)", "(effect/drop-shadow.h)", "(effect/gaussian-blur.h)", "(effect/blur-workspace.h)",
        "(core/blend-operator.h)", "(core/canvas.h)", "(core/canvas-info.h)", "(core/gradient.h)", "(core/paint.h)",
        "(core/framebuffer-surface.h)", "(core/failure.h)", "(core/window-surface.h)",
        "(geometry/antialias.h)", "(geometry/rect.h)", "(geometry/affine.h)",
        "(geometry/fill-rule.h)", "(geometry/path-command.h)", "(geometry/raster-bounds.h)", "(geometry/trapezoid.h)",
        "(geometry/path.h)", "(geometry/region.h)", "(geometry/pixel-rect.h)", "(geometry/path-operation.h)", "(geometry/point.h)",
        "(geometry/stroke.h)", "(geometry/stroke-style.h)", {prefixdir = "components/picasso"})

    if workers and backend == "macos" and has_config("picasso_simd") and has_config("picasso_neon") and has_config("picasso_parallel_fill") then
        add_defines("XOS_PICASSO_PARALLEL_FILL")
        add_files("opt/fill-workers.cc")
    end

    if optimized then
        add_defines("XOS_PICASSO_POLYGON_GROUPS", "XOS_PICASSO_BOOLEAN_CACHE")
        add_files("geometry/polygon-groups.cc")
    end

    if coverage_cache then
        add_defines("XOS_PICASSO_COVERAGE_CACHE")
        add_defines("XOS_PICASSO_RADIAL_TABLE_KIB=" .. get_config("picasso_radial_table_kib"))
        add_files("opt/row-match.cc", "effect/verified-blur.cc", "geometry/coverage-cache.cc", "geometry/stroke-cache.cc", "core/solid-tile-cache.cc", "opt/gradient-runs.cc")
    end

    if optimized and has_config("picasso_simd") and has_config("picasso_neon") and has_config("picasso_sme") and apple and backend ~= "watchos" then
        add_files("opt/raster-sme.cc")
        add_defines("XOS_PICASSO_SME")
    end

    if coverage_cache and has_config("picasso_raster_page_copy") and apple and backend ~= "watchos" then
        add_files("platform/apple/raster-pages.cc")
        add_defines("XOS_PICASSO_RASTER_PAGE_COPY")
    end

    if workers and has_config("picasso_parallel_blur") and exceptions and
        (profile.pthread or profile.desktop) then
        add_defines("XOS_PICASSO_PARALLEL_BLUR")
        if profile.pthread then
            add_syslinks("pthread", {public = true})
        end
    end

    if has_config("picasso_glm") then
        add_defines("XOS_PICASSO_HAS_GLM=1", {public = true})
        add_headerfiles("(geometry/glm-transform.h)", {prefixdir = "components/picasso"})
        if use_glm_package then
            add_packages("glm", {public = true})
        else
            add_sysincludedirs(glm_include, {public = true})
        end
    end

    if has_config("picasso_svg") then
        add_files("geometry/ellipse-arc.cc",
            "svg/color.cc", "svg/coordinates.cc", "svg/gradient-source.cc",
            "svg/number-list.cc", "svg/path-data.cc", "svg/shapes.cc", "svg/style.cc",
            "svg/svg-document.cc", "svg/svg-tree.cc", "svg/xml-node.cc")
        add_headerfiles("(svg/svg-document.h)", {prefixdir = "components/picasso"})
        add_defines("XOS_PICASSO_HAS_SVG=1", {public = true})
    end

    if has_config("picasso_fonts") then
        if coverage_cache then
            add_files("core/text-tile.cc")
        end
        add_files("core/canvas-text.cc", "font/text-layout.cc", "font/glyph-mask.cc", "font/glyph-cache.cc", "font/true-type-font.cc", "geometry/glyph-outline.cc")
        add_headerfiles("(font/text-layout.h)", "(font/text-line.h)", "(font/text-metrics.h)", "(font/font-metrics.h)", "(font/text-options.h)", "(font/glyph-cache.h)", "(font/glyph-cache-options.h)", "(font/glyph-mapping.h)", "(font/glyph-cache-stats.h)", "(font/glyph-mask.h)", "(font/true-type-font.h)", {prefixdir = "components/picasso"})
        add_defines("XOS_PICASSO_HAS_FONTS=1", {public = true})
    end

    if not exceptions then
        add_defines("XOS_PICASSO_NO_EXCEPTIONS=1", {public = true})
    elseif backend == "emscripten" then
        add_cxxflags("-fexceptions", {force = true, public = true})
        add_ldflags("-fexceptions", {force = true, public = true})
    end

    if enabled_by_default("picasso_file_io", not wasi) then
        add_defines("XOS_PICASSO_HAS_FILE_IO=1", {public = true})
    end

    if has_config("picasso_esp32_display") then
        add_files("platform/esp32/esp32-display-surface.cc")
        add_headerfiles("(platform/esp32/esp32-display-surface.h)", {prefixdir = "components/picasso"})
        add_defines("XOS_PICASSO_HAS_ESP32_DISPLAY=1", {public = true})
    end

    if has_config("picasso_image_load") then
        add_files("images/image-load.cc")
        add_defines("XOS_PICASSO_HAS_IMAGE_LOAD=1", {public = true})
        if use_stb_package then
            add_packages("stb")
        else
            add_sysincludedirs(stb_include)
        end
    end

    if apple and has_config("picasso_core_video") then
        add_files("platform/apple/pixel-buffer-canvas.cc")
        add_defines("XOS_PICASSO_HAS_CORE_VIDEO=1", {public = true})
        add_frameworks("CoreVideo", "CoreFoundation", {public = true})
    end

    if has_config("picasso_native_window") then
        if apple then
            add_files("platform/apple/frame-image.cc")
            add_frameworks("CoreGraphics", "CoreFoundation", {public = true})
        end
        if profile.window then
            local adapter = "platform/" .. profile.window
            if apple then
                add_files(adapter .. ".mm", {mxxflags = "-fobjc-arc"})
            else
                add_files(adapter .. ".cc")
            end
            add_headerfiles("(" .. adapter .. ".h)", {prefixdir = "components/picasso"})
            add_defines("XOS_PICASSO_HAS_" .. profile.feature .. "=1", {public = true})
            for _, framework in ipairs(profile.frameworks or {}) do
                add_frameworks(framework, {public = true})
            end
            for _, library in ipairs(profile.libraries or {}) do
                add_syslinks(library, {public = true})
            end
        end

        -- A missing protocol is unavailable. A false default permits explicit opt-in.
        if profile.x11 ~= nil and enabled_by_default("picasso_x11", profile.x11) then
            add_files("platform/linux/x11-window-surface.cc")
            add_headerfiles("(platform/linux/x11-window-surface.h)", {prefixdir = "components/picasso"})
            add_defines("XOS_PICASSO_HAS_X11=1", {public = true})
            add_syslinks("X11", {public = true})
        end
        if profile.wayland and has_config("picasso_wayland") then
            add_files("platform/linux/wayland-window-surface.cc")
            add_headerfiles("(platform/linux/wayland-window-surface.h)", {prefixdir = "components/picasso"})
            add_defines("XOS_PICASSO_HAS_WAYLAND=1", {public = true})
            add_syslinks("wayland-client", {public = true})
            if profile.shm_rt then
                add_syslinks("rt", {public = true})
            end
        end
    end

    if optimized and has_config("picasso_simd") then
        if profile.wasm and has_config("picasso_wasm") then
            add_cxxflags("-msimd128", {force = true})
        end
        add_files("opt/composite-opt.cc")
        add_defines("XOS_PICASSO_SIMD")
        for _, isa in ipairs({"sse2", "avx2", "neon", "wasm"}) do
            if has_config("picasso_" .. isa) then
                add_files("opt/composite-" .. isa .. ".cc")
                add_defines("XOS_PICASSO_" .. isa:upper())
            end
        end
        if has_config("picasso_neon") then
            add_files("opt/box-blur-neon.cc", "opt/gaussian-row-neon.cc")
            add_defines("XOS_PICASSO_BLUR_NEON")
            if profile.accelerate and is_arch("arm64", "arm64e", "arm64.*") and has_config("picasso_accelerate_blur") then
                add_files("opt/gaussian-matrix.cc")
                add_frameworks("Accelerate", {public = true})
                add_defines("XOS_PICASSO_GAUSSIAN_MATRIX")
            end
        end
    end

target_end()

if standalone then
    includes("../../benchmark/picasso/xmake.lua")
    if XOS_PICASSO_XPU.enabled then
        includes("../../benchmark/picasso/xpu/xmake.lua")
    end
end
