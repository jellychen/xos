-- Exercise the real selector with failing factories and no driver dependencies.
target("picasso-xpu-selection-tests")
    set_default(false)
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_defines("XOS_PICASSO_HAS_XPU", "XOS_XPU_METAL", "XOS_XPU_VULKAN")
    add_files("backend-selection.cc", "../../../components/picasso/xpu/platform/device.cc")
    add_tests("selection")
target_end()

target("picasso-xpu-tests")
    set_default(false)
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("picasso")
    add_files("tests.cc", "pixel-tests.cc")
    if XOS_PICASSO_XPU.metal or XOS_PICASSO_XPU.d3d12 or XOS_PICASSO_XPU.vulkan then
        add_tests("pixels")
    end
target_end()

target("picasso-xpu-smoke")
    set_default(false)
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("picasso")
    add_files("smoke.cc")
    if XOS_PICASSO_XPU.metal or XOS_PICASSO_XPU.d3d12 or XOS_PICASSO_XPU.vulkan then
        add_tests("smoke")
    end
target_end()

target("picasso-xpu-scenes")
    set_default(false)
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("picasso")
    add_files("random-scenes.cc", "scene-step.cc")
    if XOS_PICASSO_XPU.metal or XOS_PICASSO_XPU.d3d12 or XOS_PICASSO_XPU.vulkan then
        add_tests("random-scenes")
    end
target_end()

if XOS_PICASSO_XPU.gles and has_config("picasso_xpu_has_egl") then
    target("picasso-xpu-gles-host")
        set_default(false)
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("picasso")
        add_files("pixel-tests.cc")
        add_files("gles-host.cc")
        local include = get_config("picasso_xpu_include") or ""
        if include ~= "" then
            add_sysincludedirs(include)
        end
        add_syslinks("EGL")
        if has_config("picasso_xpu_gles_link") then
            add_defines("XOS_XPU_TEST_LINK")
        end
    target_end()
end

if XOS_PICASSO_XPU.vulkan then
    target("picasso-xpu-vulkan-host")
        set_default(false)
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("picasso")
        add_files("pixel-tests.cc")
        add_files("vulkan-host.cc")
        local include = get_config("picasso_xpu_include") or ""
        if include ~= "" then
            add_sysincludedirs(include)
        end
    target_end()
end

if XOS_PICASSO_XPU.metal then
    target("picasso-xpu-metal-host")
        set_default(false)
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("picasso")
        add_files("pixel-tests.cc")
        add_files("metal-host.mm", {mxxflags = {"-fobjc-arc", "-std=c++20"}})
    target_end()
end

if XOS_PICASSO_XPU.d3d12 then
    target("picasso-xpu-d3d12-host")
        set_default(false)
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("picasso")
        add_files("pixel-tests.cc", "d3d12-host.cc")
    target_end()
end

local reference = get_config("picasso_xpu_reference") or ""
if reference ~= "" and XOS_PICASSO_XPU.metal and is_plat("macosx") then
    local cairo = get_config("picasso_xpu_cairo") or ""
    -- Keep both reference executables on the same Skia build and feature set.
    local function configure_graphite_reference()
        add_defines("SK_RELEASE", "SK_GRAPHITE", "SK_DAWN", "SK_HIDE_PATH_EDIT_METHODS")
        local output = path.join(reference, "out/xcross")
        add_sysincludedirs(reference, path.join(reference, "third_party/externals/dawn/include"),
            path.join(output, "gen/third_party/dawn/include"))
        add_linkdirs(output)
        if cairo ~= "" then
            -- This prefix also supplies the PNG, JPEG and WebP codecs linked by Skia.
            add_linkdirs(path.join(cairo, "lib"))
        end
        add_links("skia", "skcms", "dawn_combined", "png", "z", "jpeg", "webp", "webpdemux")
        add_frameworks("Metal", "Cocoa", "QuartzCore", "CoreGraphics", "CoreText", "IOSurface", "IOKit")
    end

    target("picasso-xpu-skia-tests")
        set_default(false)
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("picasso")
        add_defines("XOS_PICASSO_SKIA_ORACLE")
        add_files("smoke.cc", "skia-oracle.cc", "skia-scenes.cc")
        configure_graphite_reference()
        local pathops = get_config("picasso_bench_skia_pathops") or ""
        if pathops ~= "" and pathops ~= "builtin" then
            add_ldflags(pathops, {force = true})
        end
        add_tests("skia-pixels")
    target_end()

    target("picasso-xpu-comparison")
        set_default(false)
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("picasso")
        add_files("comparison.cc")
        if cairo ~= "" then
            add_sysincludedirs(path.join(cairo, "include"))
            add_links("cairo")
            add_defines("XOS_COMPARE_CAIRO")
        end
        configure_graphite_reference()
    target_end()
end

-- The reference implementation is compiled only into this optional differential test.
local skia = get_config("picasso_bench_skia_root") or ""
local libraries = get_config("picasso_bench_skia_libdir") or ""
if skia ~= "" and libraries ~= "" then
    target("picasso-xpu-triangle-tests")
        set_default(false)
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("picasso")
        add_files("triangle-tests.cc")
        for _, source in ipairs({"GrTriangulator.cpp", "GrAATriangulator.cpp", "GrPathUtils.cpp"}) do
            add_files(path.join(skia, "src/gpu/ganesh/geometry", source))
        end
        add_defines("SK_RELEASE", "SK_HIDE_PATH_EDIT_METHODS")
        add_cxxflags(is_plat("windows") and "/fp:precise" or "-ffp-contract=off")
        add_sysincludedirs(skia)
        add_linkdirs(libraries)
        add_links("skia", "skcms")
        if is_plat("macosx") then
            add_frameworks("CoreFoundation", "CoreGraphics", "CoreText", "Foundation")
        end
    target_end()
end

-- Keep allocation interception out of timing binaries and the product library.
target("picasso-xpu-allocation-tests")
    set_default(false)
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("picasso")
    add_files("allocation-tests.cc")
    add_tests("warm-sweep")
target_end()
