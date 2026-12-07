includes("leveldb-package.lua")
local runtime = is_plat("android") and "c++_shared" or nil
add_requires("xos_store_leveldb 1.23", {system = false, configs = {runtimes = runtime}})
add_requireconfs("xos_store_leveldb.xos_store_snappy", {system = false, configs = {runtimes = runtime}})

target("local_store")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/store"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    add_includedirs("../..", {public = true})
    add_headerfiles("(kv.h)", {prefixdir = "components/store"})
    add_files("kv.cc", "kv-env.cc")
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    add_packages("xos_store_leveldb", {public = true})
target_end()
