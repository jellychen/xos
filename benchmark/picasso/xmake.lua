target("picasso_platform_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    if not has_config("picasso_exceptions") or get_config("picasso_backend") == "wasi"
        or get_config("target_os") == "wasi" or is_plat("wasi")
        or table.contains(table.wrap(get_config("toolchain")), "wasi") then
        set_exceptions("no-cxx")
    else
        set_exceptions("cxx")
    end
    add_deps("picasso")
    add_files("platform-tests.cc")
    add_tests("picasso_platform", {timeout = 30})
target_end()

target("picasso_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("picasso")
    add_files("picasso-tests.cc", "region-tests.cc", "recorder-tests.cc", "verified-blur-tests.cc")
    add_files("pixel-buffer-tests.cc", "image-effects-tests.cc", "portable-smoke.cc")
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
    local cairo = get_config("picasso_xpu_cairo") or ""
    if cairo ~= "" then
        target("picasso_cpu_comparison")
            set_kind("binary")
            set_default(false)
            set_languages("cxx20")
            set_exceptions("cxx")
            add_deps("picasso")
            add_files("cpu-comparison.cc")
            add_defines("SK_HIDE_PATH_EDIT_METHODS", "XOS_COMPARE_CAIRO")
            add_sysincludedirs(skia_root, path.join(cairo, "include"))
            add_linkdirs(skia_libdir, path.join(cairo, "lib"))
            add_links("skia", "skcms", "cairo")
            if is_plat("macosx") then
                add_frameworks("CoreFoundation", "CoreGraphics", "CoreText", "Foundation")
            end
        target_end()
    end
    if skia_pathops and skia_pathops ~= "" then
        target("picasso_pathops_tests")
            set_kind("binary")
            set_default(false)
            set_languages("cxx20")
            set_exceptions("cxx")
            add_deps("picasso")
            add_files("pathops-tests.cc")
            if cairo ~= "" then
                add_sysincludedirs(path.join(cairo, "include"))
                add_linkdirs(path.join(cairo, "lib"))
                add_links("cairo")
                add_defines("XOS_COMPARE_CAIRO")
            end
            -- The reference m144 build uses SkPathData storage.
            add_defines("SK_HIDE_PATH_EDIT_METHODS")
            add_sysincludedirs(skia_root)
            add_linkdirs(skia_libdir)
            add_links("skia", "skcms")
            if skia_pathops ~= "builtin" then
                add_ldflags(skia_pathops, {force = true})
            end
            if is_plat("macosx") then
                add_frameworks("CoreFoundation", "CoreGraphics", "CoreText", "Foundation")
            end
        target_end()
    end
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
            add_defines("XOS_PICASSO_BENCH_SKIA_PATHOPS", "SK_HIDE_PATH_EDIT_METHODS")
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
