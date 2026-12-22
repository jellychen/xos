local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("mmkv")
    add_rules("mode.debug", "mode.release")
    includes("options.lua")
end

local apple = is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros")
local native = not has_config("mmkv_stub") and
    (apple or is_plat("linux", "windows", "android", "harmony", "bsd"))
local runtime = is_plat("android") and "c++_shared" or nil
if native then
    includes("package.lua")
    -- Keep simulator, device and deployment-specific binaries in separate package caches.
    local variant = table.concat({get_config("appledev") or "", get_config("target_minver") or "",
        get_config("xcode_sdkver") or "", get_config("ndk_sdkver") or ""}, ":")
    add_requires("mmkv_core 2.4.3", {system = false,
        configs = {runtimes = runtime, sdk_variant = variant}})
end
XOS_MMKV_NATIVE = native

target("mmkv")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_headerfiles("(mmkv.h)", {prefixdir = "components/mmkv"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("mmkv.cc")
    if standalone then
        -- Cached root-level sources may write dependency files before xmake creates this path.
        after_load(function (target)
            os.mkdir(target:dependir())
        end)
    end
    if native then
        set_exceptions("cxx")
        if is_plat("windows") then
            -- Consumers must link the same self-contained archive that we install.
            add_packages("mmkv_core", {links = {}, linkdirs = {}})
        else
            add_packages("mmkv_core")
        end
        if is_plat("applexros") then
            -- Xmake 3.1 selects GNU ar -M on visionOS. Apple's ar needs libtool here.
            after_link(function (target)
                local archive = target:targetfile()
                local core = target:pkg("mmkv_core"):libraryfiles()
                local merged = os.tmpfile() .. ".a"
                os.vrunv("libtool", table.join({"-static", "-o", merged, archive}, core))
                os.mv(merged, archive)
            end)
        else
            set_policy("build.merge_archive", true)
            if is_plat("windows") then
                -- The merge rule collects project dependencies, but not package links.
                on_config(function (target)
                    local core = target:pkg("mmkv_core"):libraryfiles()
                    assert(core and #core > 0, "Missing MMKV Core static library")
                    target:add("files", core)
                end)
            end
        end
        add_files("value.cc")
        add_headerfiles("(value.h)", {prefixdir = "components/mmkv"})
        add_defines("XOS_MMKV_NATIVE", "MMKV_DISABLE_CRYPT", "MMKV_EMBED_ZLIB=1")
        if apple then
            add_defines("FORCE_POSIX")
            add_files("directory.mm", {mxxflags = "-fobjc-arc"})
            add_frameworks("Foundation", {public = true})
        else
            add_files("directory.cc")
            if is_plat("windows") then
                add_defines("UNICODE", "_UNICODE")
                add_syslinks("shell32", "ole32", "advapi32", {public = true})
            elseif is_plat("android") then
                set_runtimes(runtime)
                add_syslinks("log", "dl", {public = true})
            elseif is_plat("harmony") then
                add_syslinks("hilog_ndk.z", "dl", {public = true})
            else
                add_syslinks("pthread", {public = true})
            end
        end
    else
        add_defines("XOS_MMKV_STUB", {public = true})
    end
target_end()

if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/mmkv/xmake.lua")) then
    includes("../../benchmark/mmkv/xmake.lua")
end
