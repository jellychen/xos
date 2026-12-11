target("picasso_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("picasso")
    add_files("picasso-tests.cc", "region-tests.cc", "recorder-tests.cc", "verified-blur-tests.cc")
    if (is_plat("macosx") or is_plat("iphoneos")) and has_config("picasso_core_video") then
        add_files("pixel-buffer-tests.cc")
    end
    add_tests("picasso", {timeout = 30})
target_end()

target("picasso_bench")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("picasso")
    add_files("picasso-bench.cc")
target_end()

target("picasso_allocation_bench")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("picasso")
    add_files("allocation-bench.cc")
target_end()

local skia_pathops = get_config("picasso_bench_skia_pathops")
local skia_root = get_config("picasso_bench_skia_root")
local skia_libdir = get_config("picasso_bench_skia_libdir")
if skia_root and skia_root ~= "" and skia_libdir and skia_libdir ~= "" then
    target("picasso_skia_bench")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("picasso")
        add_files("skia-bench.cc")
        add_sysincludedirs(skia_root)
        add_linkdirs(skia_libdir)
        add_links("skia", "skcms")
        if is_plat("macosx") and has_config("picasso_fonts") and has_config("picasso_bench_skia_text") then
            add_defines("XOS_PICASSO_BENCH_SKIA_TEXT")
        end
        if skia_pathops and skia_pathops ~= "" then
            add_defines("XOS_PICASSO_BENCH_SKIA_PATHOPS")
            if skia_pathops ~= "builtin" then
                add_ldflags(skia_pathops, {force = true})
            end
        end
        if is_plat("macosx") then
            add_frameworks("CoreFoundation", "CoreGraphics", "CoreText", "Foundation")
        end
    target_end()
end


if skia_root and skia_root ~= "" and skia_libdir and skia_libdir ~= "" then
    target("picasso_frame_bench")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("picasso")
        add_files("frame-bench.cc")
        add_sysincludedirs(skia_root)
        add_linkdirs(skia_libdir)
        add_links("skia", "skcms")
        if is_plat("macosx") then
            add_frameworks("CoreFoundation", "CoreGraphics", "CoreText", "Foundation")
        end
    target_end()
    if is_plat("macosx") and has_config("picasso_bench_skia_metal") then
        target("picasso_metal_frame_bench")
            set_kind("binary")
            set_default(false)
            set_languages("cxx20")
            set_exceptions("cxx")
            add_deps("picasso")
            add_files("metal-frame-bench.mm", {mxxflags = "-fobjc-arc"})
            add_defines("SK_GANESH", "SK_METAL")
            add_sysincludedirs(skia_root)
            add_linkdirs(skia_libdir)
            add_links("skia", "skcms")
            add_frameworks("Metal", "CoreGraphics", "CoreFoundation", "CoreText", "Foundation")
        target_end()
    end
end
