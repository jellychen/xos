local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("seal")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    includes("../crypto/options.lua")
    includes("../crypto/xmake.lua")
end

if not XOS_CRYPTO_NATIVE or not CRYPTO_ALGORITHMS.hash or not CRYPTO_ALGORITHMS.signature then
    if standalone or has_config("seal_only") then
        target("seal")
            set_kind("phony")
            on_load(function ()
                raise("Seal requires Crypto with OpenSSL 3.6+, hash and signature enabled")
            end)
        target_end()
    end
    return
end

target("seal")
    set_kind(XOS_POCKET_SHARED and "shared" or "static")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("crypto", {public = true})
    add_includedirs("..", {public = true})
    add_headerfiles("(seal.h)", "(signed-string.h)", {prefixdir = "seal"})
    add_files("seal.cc", "file.cc", "signed-string.cc")
    if not standalone and not has_config("seal_only") and not has_config("hardware_code_only") and XOS_COMPONENTS and
        XOS_COMPONENTS.common and get_config("common") ~= false then
        add_deps("common")
    else
        add_files("../../common/strings/base64.cc")
        add_headerfiles("../../common/(strings/base64.h)", "../../common/(types/result.h)",
            {prefixdir = "common"})
    end
target_end()

target("seal-tool")
    set_kind("binary")
    set_basename("seal")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("seal")
    add_files("main.cc")
    if is_plat("mingw") then
        add_ldflags("-municode")
    end
target_end()

if standalone then
    includes("../../benchmark/seal/xmake.lua")
end
