local build = XOS_ZLIB_TARGET

target("zlib_support_tests")
    set_kind("binary")
    set_default(false)
    add_deps("zlib")
    add_files("tests/support-tests.cc")
    if build.platform.system == "emscripten" then
        set_filename("zlib_support_tests.js")
    elseif build.platform.system == "wasi" then
        set_filename("zlib_support_tests.wasm")
    end
    for _, codec in ipairs({"gzip", "zlib", "deflate_raw", "brotli", "zstd", "lz4", "lz4_block", "snappy", "lzf"}) do
        if build[codec] then
            add_defines("TEST_HAS_" .. codec:upper())
        end
    end
    add_tests("support", {timeout = 30})
target_end()

if build.gzip and build.zlib and build.deflate_raw and build.brotli and build.zstd and
    is_plat("macosx", "linux", "windows", "mingw") then
    target("zlib_tests")
        set_kind("binary")
        set_default(false)
        add_deps("zlib")
        add_files("tests/zlib-tests.cc")
        add_tests("zlib", {timeout = 30})
    target_end()
end

if not build.portable and is_plat("macosx", "linux", "windows", "mingw") then
    if build.lz4 or build.lz4_block or build.snappy or build.lzf then
        target("zlib_message_tests")
            set_kind("binary")
            set_default(false)
            add_deps("zlib")
            add_files("tests/message-tests.cc")
            add_tests("messages", {timeout = 30})
        target_end()
    end
    target("zlib_bench")
        set_kind("binary")
        set_default(false)
        add_deps("zlib")
        add_files("throughput.cc")
    target_end()
end
