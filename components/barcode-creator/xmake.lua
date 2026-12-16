if os.projectdir() == os.scriptdir() then
    set_project("barcode-creator")
end

local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))

target("barcode-creator")
    set_kind("static")
    set_languages("cxx20")
    if wasi then
        set_exceptions("no-cxx")
    end
    add_includedirs("../..", {public = true})
    add_headerfiles("(creator.h)", "(system-support.h)", {prefixdir = "components/barcode-creator"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("creator.cc", "qr-codewords.cc", "qr-symbol.cc")
target_end()
