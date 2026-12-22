if os.projectdir() == os.scriptdir() then
    set_project("zlib")
end

includes("xmake.config.lua")
local build = XOS_ZLIB_TARGET
local use = ZLIB_ALGORITHMS
local deflate = use.gzip or use.zlib or use.deflate_raw
local enabled = {
    zlib = deflate, libdeflate = deflate and use.libdeflate,
    brotli = use.brotli, zstd = use.zstd,
    lz4 = use.lz4 or use.lz4_block, snappy = use.snappy
}
local requirements = {
    zlib = "zlib 1.3.1", libdeflate = "libdeflate 1.25",
    brotli = "brotli 1.2.0", zstd = "zstd 1.5.7",
    lz4 = "lz4 1.10.0", snappy = "snappy 1.2.2"
}
local links = {
    zlib = {build.zlib_link},
    libdeflate = {is_plat("windows") and "deflate_static" or "deflate"},
    brotli = {"brotlienc", "brotlidec", "brotlicommon"},
    lz4 = {"lz4"},
    snappy = {"snappy"},
    zstd = {"zstd"}
}
local headers = {
    zlib = {"zlib.h"},
    libdeflate = {"libdeflate.h"},
    brotli = {"brotli/encode.h", "brotli/decode.h"},
    lz4 = use.lz4 and {"lz4.h", "lz4frame.h"} or {"lz4.h"},
    snappy = {"snappy-c.h"},
    zstd = {"zstd.h", "zstd_errors.h"}
}
local missing = {}

-- Pass SDK libraries by path so their directory cannot shadow unrelated libraries
-- (for example, another version of Abseil under the same installation prefix).
if build.probe and build.root ~= "" then
    -- Prefer static Apple SDK archives so runtime lookup does not depend on a
    -- package manager's installation prefix on the build machine.
    local suffixes = build.platform.apple and {".a", ".dylib"} or {".so", ".a"}
    if build.platform.windows then
        suffixes = is_plat("mingw") and {".dll.a", ".a"} or {".lib"}
    end
    local static_names = {
        zlib = "zlibstatic", zstd = "zstd_static", deflate_static = "deflatestatic",
        brotlienc = "brotlienc-static", brotlidec = "brotlidec-static",
        brotlicommon = "brotlicommon-static"
    }
    for codec, libraries in pairs(links) do
        -- A valid codec prefix can rely on the platform zlib (e.g. Apple's SDK).
        local system_zlib = codec == "zlib" and os.isdir(path.join(build.root, "include")) and
            not os.isfile(path.join(build.root, "include", "zlib.h"))
        for _, header in ipairs(headers[codec]) do
            if not system_zlib and not os.isfile(path.join(build.root, "include", header)) then
                missing[codec] = true
            end
        end
        for index, name in ipairs(libraries) do
            for _, suffix in ipairs(suffixes) do
                local file = (suffix == ".lib" and "" or "lib") .. name .. suffix
                local lib = path.join(build.root, "lib", file)
                -- Upstream CMake installs the static Windows targets under distinct names.
                if suffix == ".lib" and static_names[name] and not os.isfile(lib) then
                    lib = path.join(build.root, "lib", static_names[name] .. ".lib")
                end
                if os.isfile(lib) then
                    libraries[index] = path.absolute(lib)
                    break
                end
            end
            if not system_zlib and libraries[index] == name then
                missing[codec] = true
            end
        end
    end
end

-- Compile and link against the target SDK. No target binary runs on the host.
for codec, requirement in pairs(requirements) do
    if enabled[codec] and build.managed then
        add_requires(requirement, {optional = true})
    elseif enabled[codec] and build.probe then
        option("zlib_has_" .. codec)
            set_showmenu(false)
            set_languages("cxx20")
            -- SDK probes must link with the same CRT as the consuming target.
            local runtime = get_config("runtimes")
            if is_plat("windows") and runtime and runtime:match("^M[DT]d?$") then
                add_cxxflags("/" .. runtime, {tools = "cl", force = true})
            end
            if build.root ~= "" then
                add_sysincludedirs(path.join(build.root, "include"))
            end
            if codec == "lz4" and use.lz4 then
                add_defines("XOS_ZLIB_CHECK_LZ4_FRAME")
            end
            add_syslinks(table.unpack(links[codec]))
            on_check(function (option)
                if missing[codec] then
                    option:enable(false)
                    return
                end
                import("lib.detect.check_cxxsnippets")
                local source = io.readfile(path.join(os.scriptdir(), codec .. "-check.cc.in"))
                option:enable(check_cxxsnippets(source, {target = option}))
            end)
        option_end()
    end
end

local function available(codec)
    return enabled[codec] and ((build.managed and has_package(codec)) or
        (build.probe and not missing[codec] and has_config("zlib_has_" .. codec)))
end
local zlib = available("zlib")
local lz4 = available("lz4")
build.zlib = zlib and use.zlib
build.gzip = zlib and use.gzip
build.deflate_raw = zlib and use.deflate_raw
build.lz4 = lz4 and use.lz4
build.lz4_block = lz4 and use.lz4_block
build.snappy = available("snappy")
build.lzf = use.lzf and (build.managed or build.probe)
build.brotli = available("brotli")
build.zstd = available("zstd")
XOS_ROF_STUB = XOS_ROF_STUB or not build.zlib

target("zlib")
    set_kind("static")
    if build.zlib_link == "zlib" then
        set_basename("zlib_")
    end
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", "../../common/types/(result.h)",
        {prefixdir = "common/types"})
    add_headerfiles("(system-support.h)", "(types.h)", "(zlib.h)", {prefixdir = "components/zlib"})
    add_files("system-support.cc", "operations.cc")
    if build.portable then
        add_defines("XOS_ZLIB_PORTABLE_ONLY", {public = true})
        set_exceptions("no-cxx")
        if build.platform.system == "wasi" then
            add_cxxflags("-fno-exceptions", {force = true, public = true})
        end
    else
        set_exceptions("cxx")
        if build.platform.system == "emscripten" then
            add_cxxflags("-fexceptions", {force = true, public = true})
            add_ldflags("-fexceptions", {force = true, public = true})
        end
        if build.platform.windows then
            add_defines("NOMINMAX")
        end
        add_headerfiles("(brotli-options.h)", "(constants.h)", "(error.h)", "(mode.h)",
            "(options.h)", "(result.h)", "(stream-options.h)", "(streams.h)",
            "(zlib-base.h)", "(zstd-options.h)", {prefixdir = "components/zlib"})
        add_files("codec.cc", "error.cc", "zlib-base.cc", "zlib.cc", "unsupported.cc")
        if build.workers then
            add_deps("common")
            add_headerfiles("(async-context.h)", {prefixdir = "components/zlib"})
        else
            add_defines("XOS_ZLIB_NO_WORKERS", {public = true})
        end
        -- Keep third-party headers out of worker code. The SDK can contain an
        -- incompatible copy of a Common dependency under the same prefix.
        local sdk = {}
        if build.probe and build.root ~= "" then
            sdk.sysincludedirs = path.join(build.root, "include")
        end
        add_files("metadata.cc", "fast.cc", sdk)
        if zlib and available("libdeflate") then
            add_defines("XOS_ZLIB_HAS_LIBDEFLATE")
            if build.managed then
                add_packages("libdeflate", {public = true})
            else
                add_syslinks(links.libdeflate[1], {public = true})
            end
        end
        add_files("message-codec.cc")
        if build.lzf then
            add_files("lzf-codec.cc")
        end
        for _, format in ipairs({"gzip", "zlib", "deflate_raw", "lz4", "lz4_block", "lzf", "snappy"}) do
            if build[format] then
                add_defines("XOS_ZLIB_ENABLE_" .. format:upper())
            end
        end
        for _, codec in ipairs({"zlib", "brotli", "zstd", "lz4", "snappy"}) do
            if available(codec) then
                add_files(codec .. "-codec.cc", sdk)
                if build.managed then
                    add_packages(codec, {public = true})
                else
                    for _, link in ipairs(links[codec]) do
                        add_syslinks(link, {public = true})
                    end
                end
            else
                add_defines("XOS_ZLIB_NO_" .. codec:upper())
            end
        end
    end
target_end()
