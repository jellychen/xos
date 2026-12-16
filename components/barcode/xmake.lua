if os.projectdir() == os.scriptdir() then
    set_project("barcode")
end

local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))

target("barcode")
    set_kind("static")
    set_languages("cxx20")
    if wasi then
        set_exceptions("no-cxx")
    end
    add_includedirs("../..", {public = true})
    add_headerfiles("(barcode.h)", "(system-support.h)", {prefixdir = "components/barcode"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("barcode.cc", "binarize.cc", "qr-finder.cc", "qr-sample.cc",
              "qr-decode.cc", "reed-solomon.cc", "qr-payload.cc", "qr-encoding.cc",
              "system-support.cc")
target_end()
