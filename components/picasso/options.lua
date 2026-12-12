XOS_PICASSO_TARGETS = {
    "windows", "macos", "linux", "android", "wearos", "ios", "ipados", "watchos", "tvos",
    "visionos", "harmonyos", "openharmony", "freebsd", "netbsd", "openbsd", "dragonfly",
    "bsd", "solaris", "aix", "haiku", "cygwin", "emscripten", "wasi", "generic"
}

option("picasso_backend")
    set_default("detect")
    set_values("detect", table.unpack(XOS_PICASSO_TARGETS))
    set_showmenu(true)
    set_description("Select Picasso's target OS profile or detect it from the target toolchain")
option_end()

option("picasso_optimizations")
    set_default(true)
    set_showmenu(true)
    set_description("Enable optional raster acceleration including SIMD, coverage reuse and worker threads")
option_end()

option("picasso_threads")
    set_default(false)
    set_showmenu(true)
    set_description("Allow library-created CPU rendering workers")
option_end()

option("picasso_simd")
    set_default(true)
    set_showmenu(true)
    set_description("Compile the optional Picasso SIMD kernels")
option_end()

option("picasso_coverage_cache")
    set_default(true)
    set_showmenu(true)
    set_description("Enable bounded reuse of geometry, gradient sampling data and immutable filter results")
option_end()

option("picasso_sme")
    set_default(true)
    set_showmenu(true)
    set_description("Enable runtime-dispatched Arm SME raster fills, row copies and comparisons on Apple CPUs")
option_end()

option("picasso_raster_page_copy")
    set_default(true)
    set_showmenu(true)
    set_description("Allow copy-on-write page transfers for large private cached rasters on Apple systems")
option_end()

option("picasso_radial_table_kib")
    set_default("64")
    set_values("0", "4", "16", "64")
    set_showmenu(true)
    set_description("Maximum KiB per fractional-center radial distance table")
option_end()

option("picasso_parallel_fill")
    set_default(true)
    set_showmenu(true)
    set_description("Parallelize large contiguous fills on Apple silicon desktops")
option_end()

option("picasso_accelerate_blur")
    set_default(true)
    set_showmenu(true)
    set_description("Use single-threaded Accelerate for wide exact Gaussian kernels on Apple silicon")
option_end()

option("picasso_parallel_blur")
    set_default(true)
    set_showmenu(true)
    set_description("Use bounded CPU worker threads for large blur passes on desktop systems")
option_end()

option("picasso_svg")
    set_default(true)
    set_showmenu(true)
    set_description("Compile SVG vector documents drawn by the portable Canvas")
option_end()

option("picasso_fonts")
    set_default(true)
    set_showmenu(true)
    set_description("Compile the portable TrueType outline decoder and glyph cache")
option_end()

option("picasso_glm")
    set_default(false)
    set_showmenu(true)
    set_description("Enable interoperable GLM planar transformations")
option_end()

option("picasso_glm_include")
    set_default("")
    set_showmenu(true)
    set_description("Directory containing an existing glm/ include tree")
option_end()

option("picasso_image_load")
    set_default(false)
    set_showmenu(true)
    set_description("Enable image decoding using an external stb_image header")
option_end()

option("picasso_core_video")
    set_default(true)
    set_showmenu(true)
    set_description("Enable direct Apple Core Video BGRA drawing targets")
option_end()

option("picasso_native_window")
    set_default(false)
    set_showmenu(true)
    set_description("Build the native window adapters where available")
option_end()

option("picasso_x11")
    set_default("auto")
    set_showmenu(true)
    set_description("Include X11 (auto, y, n). Auto enables it on Unix desktops except Cygwin.")
option_end()

option("picasso_wayland")
    set_default(true)
    set_showmenu(true)
    set_description("Include Wayland shared-memory presentation on Linux and BSD")
option_end()

option("picasso_exceptions")
    set_default(true)
    set_showmenu(true)
    set_description("Enable C++ exceptions; use the fault handler when disabled")
option_end()

option("picasso_file_io")
    set_default("auto")
    set_showmenu(true)
    set_description("Enable file-backed font and image APIs (auto, y, n). Auto excludes WASI.")
option_end()

option("picasso_esp32_display")
    set_default(false)
    set_showmenu(true)
    set_description("Build the ESP32 RGB565 panel callback adapter")
option_end()

option("picasso_stb_include")
    set_default("")
    set_showmenu(true)
    set_description("Directory containing the externally installed stb_image.h")
option_end()

option("picasso_bench_skia_root")
    set_default("")
    set_showmenu(true)
    set_description("Optional Skia include root for the standalone CPU comparison benchmark")
option_end()

option("picasso_bench_skia_libdir")
    set_default("")
    set_showmenu(true)
    set_description("Directory with the Skia CPU raster benchmark libraries")
option_end()

option("picasso_bench_skia_text")
    set_default(false)
    set_showmenu(true)
    set_description("Include optional CoreText-backed Skia font comparisons on macOS")
option_end()

option("picasso_bench_skia_metal")
    set_default(false)
    set_showmenu(true)
    set_description("Build the optional macOS frame benchmark against a Metal-enabled Ganesh library")
option_end()

option("picasso_bench_skia_pathops")
    set_default("")
    set_showmenu(true)
    set_description("Optional Skia PathOps archive for benchmark comparisons, or builtin")
option_end()

for _, isa in ipairs({"sse2", "avx2", "neon", "wasm"}) do
    option("picasso_" .. isa)
        set_default(true)
        set_showmenu(true)
        set_description("Compile Picasso's " .. isa .. " compositor on supported targets")
    option_end()
end
