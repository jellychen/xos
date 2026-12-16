package("mmkv_core")
    set_homepage("https://github.com/Tencent/MMKV")
    set_description("Tencent MMKV Core for the XOS settings component")
    set_license("BSD-3-Clause")
    set_urls("https://github.com/Tencent/MMKV/archive/refs/tags/v$(version).tar.gz")
    add_versions("2.4.3", "fece793498954273b7a9903f19ce4057b4bdc4e5af093503fdaf8afeb9de3419")
    add_configs("sdk_variant", {description = "Target SDK and deployment variant",
                                default = "", type = "string"})
    add_links("mmkv_core")

    on_install(function (package)
        -- Build only the C++ core. The POSIX interface keeps Apple headers usable in C++.
        io.writefile("xmake.lua", [[
            add_rules("mode.debug", "mode.release")
            target("mmkv_core")
                set_kind("static")
                set_languages("cxx20")
                set_exceptions("cxx")
                add_defines("MMKV_EMBED_ZLIB=1", "MMKV_DISABLE_CRYPT")
                add_includedirs("Core")
                -- AESCrypt.cpp provides record padding even with encryption disabled.
                add_files("Core/*.cpp", "Core/aes/AESCrypt.cpp", "Core/aes/openssl/openssl_md5_*.cpp",
                          "Core/crc32/*.cpp", "Core/crc32/zlib/*.cpp")
                add_headerfiles("Core/(*.h)", {prefixdir = "MMKV"})
                if is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros") then
                    add_defines("FORCE_POSIX")
                elseif is_plat("windows") then
                    add_defines("UNICODE", "_UNICODE")
                end
            target_end()
        ]])
        import("package.tools.xmake").install(package)
    end)
package_end()
