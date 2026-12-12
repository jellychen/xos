local standalone = os.projectdir() == os.scriptdir()
local version = "0.1.0"
if standalone then
    set_project("store-db")
    set_version(version)
    add_rules("mode.debug", "mode.release")
    includes("../../../common/build-options.lua")
    includes("../../../common/platform.lua")
    includes("../options.lua")
end

local build = xos_store_build("sqlite3")
local runtime = is_plat("android") and "c++_shared" or nil
if build.managed then
    add_requires("sqlite3 3.53.0+400", {
        system = false, optional = true, configs = {shared = false, runtimes = runtime}
    })
    build.native = has_package("sqlite3")
elseif build.probe then
    local source = path.join(os.scriptdir(), "sqlite-check.cc.in")
    build.native = xos_store_check_sdk(build, "sqlite3", source, {"sqlite3"})
end
XOS_STORE_DB_BUILD = build

rule("nxr.store_db.sdk")
    after_install(function (target)
        import("core.base.option")
        if not target:installdir() or option.get("libraries") == false then
            return
        end

        local sqlite = target:pkg("sqlite3")
        local sqlite_name = target:is_plat("windows") and "sqlite3.lib" or "libsqlite3.a"
        local libdir = target:libdir()
        if sqlite then
            local sqlite_dir = path.join(libdir, "nxr-store-db")
            local sqlite_source = path.join(sqlite:installdir(), "lib", sqlite_name)
            assert(os.isfile(sqlite_source), "Missing static SQLite archive: " .. sqlite_source)
            os.vcp(sqlite_source, path.join(sqlite_dir, sqlite_name))
        end
        if option.get("headers") == false then
            return
        end

        if sqlite then
            local sqlite_include = path.join(target:includedir(), "nxr-store-db")
            os.vcp(path.join(sqlite:installdir(), "include", "sqlite3.h"),
                path.join(sqlite_include, "sqlite3.h"))
            os.vcp(path.join(sqlite:installdir(), "include", "sqlite3ext.h"),
                path.join(sqlite_include, "sqlite3ext.h"))
        end
        local cmakedir = path.join(libdir, "cmake", "NXRStoreDb")
        local fields = {
            VERSION = target:get("version"),
            INCLUDE_DIR = path.unix(path.relative(target:includedir(), cmakedir)),
            STORE_LIBRARY = path.filename(target:targetfile()),
            SQLITE_LIBRARY = sqlite_name,
            BACKEND = target:values("store_db.backend"),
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
        if target:values("store_db.backend") == "bundled" then
            os.tryrm(path.join(libdir, "nxr-store-db", sqlite_name))
            os.tryrm(path.join(includedir, "sqlite3.h"))
            os.tryrm(path.join(includedir, "sqlite3ext.h"))
        end
        os.tryrm(path.join(cmakedir, "NXRStoreDbConfig.cmake"))
        os.tryrm(path.join(cmakedir, "NXRStoreDbConfigVersion.cmake"))
    end)
rule_end()

target("store_db")
    set_version(version)
    add_rules("nxr.store_db.sdk")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", "(database.h)", "(table.h)", {prefixdir = "components/store/db"})
    add_headerfiles("../../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../../..", {public = true})
    xos_store_export_backend("sqlite", build.native, "components/store/db", "../store-backend.h.in")
    if build.native then
        set_exceptions("cxx")
        add_headerfiles("(column.h)", "(predicate.h)", "(sql-error.h)", "(statement.h)",
            "(table-options.h)", "(table-sql.h)", {prefixdir = "components/store/db"})
        add_files("database.cc", "sql-error.cc", "statement.cc", "table-sql.cc")
        if build.managed then
            set_values("store_db.backend", "bundled")
            add_packages("sqlite3", {public = true})
        else
            set_values("store_db.backend", "system")
            add_options("store_has_sqlite3", {public = true})
        end
    else
        set_values("store_db.backend", "unsupported")
        set_exceptions("no-cxx")
    end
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
