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
    target("picasso-xpu-comparison")
        set_default(false)
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("picasso")
        add_files("comparison.cc")
        local cairo = get_config("picasso_xpu_cairo") or ""
        if cairo ~= "" then
            add_sysincludedirs(path.join(cairo, "include"))
            add_linkdirs(path.join(cairo, "lib"))
            add_links("cairo")
            add_defines("XOS_COMPARE_CAIRO")
        end
        add_defines("SK_RELEASE", "SK_GRAPHITE", "SK_DAWN", "SK_HIDE_PATH_EDIT_METHODS")
        local output = path.join(reference, "out/xcross")
        add_sysincludedirs(reference, path.join(reference, "third_party/externals/dawn/include"),
            path.join(output, "gen/third_party/dawn/include"))
        add_linkdirs(output)
        add_links("skia", "skcms", "dawn_combined", "png", "z", "jpeg", "webp", "webpdemux")
        add_frameworks("Metal", "Cocoa", "QuartzCore", "CoreGraphics", "CoreText", "IOSurface", "IOKit")
    target_end()
end
