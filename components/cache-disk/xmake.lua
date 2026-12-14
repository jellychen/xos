local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("cache-disk")
    add_rules("mode.debug", "mode.release")
end

local system_sqlite = is_plat("macosx", "iphoneos", "appletvos", "watchos", "applexros", "linux") and
    not get_config("cross")
if not system_sqlite then
    add_requires("sqlite3 3.53.0+400", {
        system = false, configs = {shared = false, runtimes = is_plat("android") and "c++_shared" or nil}
    })
end

target("cache_disk")
    set_kind("static")
    set_languages("cxx20")
    set_exceptions("cxx")
    if standalone then
        before_build(function (target)
            -- Module-root sources use a /./ dependency path on clean standalone builds.
            os.mkdir(target:dependir())
        end)
    end
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    if is_plat("linux", "bsd") then
        add_syslinks("pthread", {public = true})
    end
    add_files("*.cc")
    add_headerfiles("(cache.h)", "(stats.h)", "(entry.h)", "(iterator.h)",
        "(io-queue.h)", {prefixdir = "components/cache-disk"})
    add_includedirs("../..", {public = true})
    if system_sqlite then
        add_syslinks("sqlite3", {public = true})
    else
        add_packages("sqlite3", {public = true})
    end
target_end()

if standalone then
    includes("../../benchmark/cache-disk/xmake.lua")
end
