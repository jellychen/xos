local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("store")
    add_rules("mode.debug", "mode.release")
    includes("../../common/build-options.lua")
    includes("../../common/platform.lua")
    includes("options.lua")
end

local build = xos_store_build("leveldb")
local runtime = is_plat("android") and "c++_shared" or nil
if build.managed then
    includes("leveldb-package.lua")
    add_requires("xos_store_leveldb 1.23", {
        system = false, optional = true, configs = {runtimes = runtime}
    })
    add_requireconfs("xos_store_leveldb.xos_store_snappy", {
        system = false, configs = {runtimes = runtime}
    })
    build.native = has_package("xos_store_leveldb")
elseif build.probe then
    local source = path.join(os.scriptdir(), "leveldb-check.cc.in")
    build.native = xos_store_check_sdk(build, "leveldb", source, {"leveldb", "snappy"})
end
XOS_STORE_KV_BUILD = build

target("store")
    set_kind(XOS_POCKET_SHARED and "shared" or "static")
    set_languages("cxx20")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", "(kv.h)", {prefixdir = "components/store"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_includedirs("../..", {public = true})
    xos_store_export_backend("leveldb", build.native, "components/store", "store-backend.h.in")
    if standalone then
        after_load(function (target)
            -- Xmake writes dependencies for module-root config files during configuration.
            os.mkdir(target:dependir())
        end)
    end
    if runtime then
        set_runtimes(runtime)
    end
    if build.native then
        set_exceptions("cxx")
        add_files("kv.cc", "kv-env.cc")
        if build.managed then
            add_packages("xos_store_leveldb", {public = true})
        else
            add_options("store_has_leveldb", {public = true})
        end
    else
        set_exceptions("no-cxx")
    end
target_end()

if standalone then
    includes("../../benchmark/store/xmake.lua")
end
