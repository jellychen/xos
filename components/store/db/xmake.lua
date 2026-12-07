local standalone = os.projectdir() == os.scriptdir()
local version = "0.1.0"
if standalone then
    set_project("store-db")
    set_version(version)
    add_rules("mode.debug", "mode.release")
end

local runtime = is_plat("android") and "c++_shared" or nil
add_requires("sqlite3 3.53.0+400", {system = false, configs = {shared = false, runtimes = runtime}})

rule("nxr.store_db.sdk")
    after_install(function (target)
        import("core.base.option")
        if not target:installdir() or option.get("libraries") == false then
            return
        end

        local sqlite = assert(target:pkg("sqlite3"), "The store SDK requires its SQLite package")
        local sqlite_name = target:is_plat("windows") and "sqlite3.lib" or "libsqlite3.a"
        local libdir = target:libdir()
        local sqlite_dir = path.join(libdir, "nxr-store-db")
        local sqlite_source = path.join(sqlite:installdir(), "lib", sqlite_name)
        assert(os.isfile(sqlite_source), "Missing static SQLite archive: " .. sqlite_source)
        os.vcp(sqlite_source, path.join(sqlite_dir, sqlite_name))
        if option.get("headers") == false then
            return
        end

        local sqlite_include = path.join(target:includedir(), "nxr-store-db")
        os.vcp(path.join(sqlite:installdir(), "include", "sqlite3.h"),
            path.join(sqlite_include, "sqlite3.h"))
        os.vcp(path.join(sqlite:installdir(), "include", "sqlite3ext.h"),
            path.join(sqlite_include, "sqlite3ext.h"))
        local cmakedir = path.join(libdir, "cmake", "NXRStoreDb")
        local fields = {
            VERSION = target:get("version"),
            INCLUDE_DIR = path.unix(path.relative(target:includedir(), cmakedir)),
            STORE_LIBRARY = path.filename(target:targetfile()),
            SQLITE_LIBRARY = sqlite_name,
        }
        os.mkdir(cmakedir)
        for _, name in ipairs({"NXRStoreDbConfig.cmake", "NXRStoreDbConfigVersion.cmake"}) do
            local template = path.join(target:scriptdir(), name .. ".in")
            local content = io.readfile(template):gsub("@([A-Z_]+)@", fields)
            io.writefile(path.join(cmakedir, name), content)
        end
    end)
    after_uninstall(function (target)
        if not target:installdir() then
            return
        end
        local sqlite_name = target:is_plat("windows") and "sqlite3.lib" or "libsqlite3.a"
        local libdir = target:libdir()
        local includedir = path.join(target:includedir(), "nxr-store-db")
        local cmakedir = path.join(libdir, "cmake", "NXRStoreDb")
        os.tryrm(path.join(libdir, "nxr-store-db", sqlite_name))
        os.tryrm(path.join(includedir, "sqlite3.h"))
        os.tryrm(path.join(includedir, "sqlite3ext.h"))
        os.tryrm(path.join(cmakedir, "NXRStoreDbConfig.cmake"))
        os.tryrm(path.join(cmakedir, "NXRStoreDbConfigVersion.cmake"))
    end)
rule_end()

target("store_db")
    set_version(version)
    add_rules("nxr.store_db.sdk")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/store/db"})
    add_headerfiles("../../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_includedirs("../../..", {public = true})
    add_headerfiles("(column.h)", "(database.h)", "(predicate.h)", "(sql-error.h)", "(statement.h)",
        "(table.h)", "(table-options.h)", "(table-sql.h)", {prefixdir = "components/store/db"})
    add_files("database.cc", "sql-error.cc", "statement.cc", "table-sql.cc")
    add_packages("sqlite3", {public = true})
    if standalone then
        before_build(function (target)
            -- The dependency path for module-root sources contains /. on a clean xmake build.
            os.mkdir(target:dependir())
        end)
    end
    if runtime then
        set_runtimes(runtime)
    end
target_end()

if standalone then
    includes("../../../benchmark/store/db/xmake.lua")
end
