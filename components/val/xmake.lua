local wasi = is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi"))

target("val")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/val"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_includedirs("../..", {public = true})
    add_headerfiles("(type.h)", "(value.h)", "(codec.h)", {prefixdir = "components/val"})
    add_files("clone.cc", "codec-read.cc", "codec-write.cc", "conversion.cc", "mutation.cc",
              "payload.cc", "value.cc")
    if is_plat("wasm") and not wasi then
        add_ldflags("-fexceptions", {public = true, force = true})
    end
target_end()
