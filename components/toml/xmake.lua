target("toml")
    set_kind("static")
    set_basename("xos_toml")
    set_exceptions("cxx")
    add_includedirs("../..", {public = true})
    add_headerfiles("(toml.h)", "(toml-error.h)", "(vendor/toml.hpp)",
        {prefixdir = "components/toml"})
    add_files("toml.cc")
target_end()
