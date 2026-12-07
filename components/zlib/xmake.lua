local dependencies_root = get_config("zlib_deps_root")
local use_sdk = dependencies_root and dependencies_root ~= ""

if not use_sdk then
    add_requires("zlib 1.3.1", "brotli 1.2.0", "zstd 1.5.7")
end

target("zlib")
    add_headerfiles("(system-support.h)", {prefixdir = "components/zlib"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_basename("xos_zlib")
    add_includedirs("../..", {public = true})
    add_headerfiles("(async-context.h)", "(brotli-options.h)", "(constants.h)", "(error.h)", "(mode.h)",
        "(options.h)", "(result.h)", "(stream-options.h)", "(streams.h)", "(types.h)",
        "(zlib-base.h)", "(zlib.h)", "(zstd-options.h)", {prefixdir = "components/zlib"})
    add_files("*.cc")
    add_deps("common")

    if use_sdk then
        add_sysincludedirs(path.join(dependencies_root, "include"))
        add_linkdirs(path.join(dependencies_root, "lib"), {public = true})
        add_links("brotlienc", "brotlidec", "brotlicommon", "zstd", {public = true})
        add_syslinks("z", {public = true})
    else
        add_packages("zlib", "brotli", "zstd", {public = true})
    end
target_end()
