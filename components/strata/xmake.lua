local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("strata")
    add_rules("mode.debug", "mode.release")
end

includes("xmake.config.lua")

for name, enabled in pairs(STRATA_MODULES) do
    option("strata_" .. name)
        set_default(enabled)
        set_showmenu(true)
        set_description("Enable Strata " .. name)
    option_end()
end

option("strata_io_costs")
    set_default(false)
    set_showmenu(true)
    set_description("Measure exclusive foreground I/O costs for Strata benchmarks")
option_end()

option("strata_coverage")
    set_default(false)
    set_showmenu(true)
    set_description("Collect Clang source coverage of the Strata library")
option_end()

option("strata_fault_sites")
    set_default(false)
    set_showmenu(true)
    set_description("Instrument the Strata library for the Clang process interruption sweep")
option_end()

option("strata_unsafe_bench")
    set_default(false)
    set_showmenu(true)
    set_description("Allow disposable Strata benchmarks to disable journal synchronization")
option_end()

option("strata_fuse_root")
    set_default("")
    set_showmenu(true)
    set_description("Optional libfuse3 or WinFsp installation prefix")
option_end()
option("strata_openssl_root")
    set_default("")
    set_showmenu(true)
    set_description("Optional OpenSSL installation prefix for protected files")
option_end()

option("strata_zstd_root")
    set_default("")
    set_showmenu(true)
    set_description("Target Zstandard SDK prefix for packed LOG volumes")
option_end()

local zstd = has_config("strata_compression") and has_config("strata_metadata") and has_config("strata_zstd")
local zstd_root = get_config("strata_zstd_root") or ""
if zstd and zstd_root == "" and is_plat("macosx") then
    for _, root in ipairs({"/opt/homebrew/opt/zstd", "/usr/local/opt/zstd"}) do
        if os.isfile(path.join(root, "include/zstd.h")) and os.isfile(path.join(root, "lib/libzstd.a")) then
            zstd_root = root
            break
        end
    end
end
local zstd_system = is_plat("linux") and is_host("linux") and os.isfile("/usr/include/zstd.h")
if zstd and zstd_root == "" and not zstd_system then
    add_requires("zstd 1.5.7")
end

if is_plat("windows") and has_config("strata_compression") then
    add_requires("zlib 1.3.1")
end

-- Only the extension needs a Tahoe deployment target. The host still supports NFSv3.
if is_plat("macosx") and has_config("strata_mount") then
    target("strata_fskit")
        set_kind("phony")
        set_default(false)
        on_build(function (target)
            local script = path.join(target:scriptdir(), "platform/macos/native/extension/build.py")
            local output = path.join(path.absolute(target:targetdir()), "StrataFS")
            os.execv("python3", {script, output, target:arch()})
        end)
    target_end()
end

target("strata")

    set_kind(XOS_POCKET_SHARED and "shared" or "static")
    on_load(function ()
        if not has_config("strata_metadata") and not has_config("strata_sqlite") then
            raise("Strata needs a metadata backend. Enable --strata_metadata=y or --strata_sqlite=y.")
        end
    end)
    set_languages("cxx20")
    set_exceptions("no-cxx")
    if standalone then
        before_build(function (target)
            os.mkdir(target:dependir())
        end)
    end
    add_includedirs("../..", {public = true})
    if has_config("strata_io_costs") then
        add_defines("STRATA_IO_COSTS", {public = true})
    end
    if has_config("strata_coverage") then
        add_cxflags("-fprofile-instr-generate", "-fcoverage-mapping", "-fprofile-update=atomic", {force = true})
        add_mxxflags("-fprofile-instr-generate", "-fcoverage-mapping", "-fprofile-update=atomic", {force = true})
        add_ldflags("-fprofile-instr-generate", {force = true, public = true})
    end
    if has_config("strata_fault_sites") then
        add_cxflags("-fsanitize-coverage=trace-pc-guard,no-prune", {force = true})
        add_mxxflags("-fsanitize-coverage=trace-pc-guard,no-prune", {force = true})
    end
    add_files("fs/*.cc", "platform/*.cc")
    if has_config("strata_metadata") then
        add_files("fs/metadata/*.cc")
    end
    if has_config("strata_unsafe_bench") and has_config("strata_perf") then
        add_defines("STRATA_UNSAFE_BENCH", {public = true})
    end
    if not is_plat("windows") then
        add_files("platform/posix/*.cc|volume-file.cc")
        if is_plat("linux") then
            add_syslinks("pthread", {public = true})
        end
    end
    for name, _ in pairs(STRATA_MODULES) do
        if not has_config("strata_" .. name) then
            add_defines("STRATA_NO_" .. name:upper(), {public = true})
        end
    end
    add_headerfiles("(fs/branch.h)", "(fs/branch-choice.h)", "(fs/branch-options.h)", "(fs/branch-query.h)",
                    "(fs/branch-result.h)", "(fs/dev-cxx.h)", "(fs/dev-file.h)", "(fs/snapshot-view.h)",
                    "(fs/dev.h)", "(fs/file-version.h)", "(fs/block.h)", "(fs/file-edit.h)", "(fs/key-store.h)",
                    "(fs/options.h)", "(fs/posix.h)", "(fs/space.h)", "(fs/version.h)",
                    "(fs/volume.h)", "(fs/workspace.h)", "(fs/workspace-volume.h)", "(platform/features.h)",
                    "(platform/mount.h)", "(platform/session.h)",
                    {prefixdir = "components/strata"})
    if has_config("strata_sqlite") then
        add_files("fs/database/sqlite/sqlite3-dev.c", {warnings = "none"})
    else
        add_files("fs/database/host-vfs.cc")
        add_files(is_plat("windows") and "platform/windows/volume-file.cc" or "platform/posix/volume-file.cc")
        if not is_plat("windows") then
            add_defines("_FILE_OFFSET_BITS=64")
        end
    end
    if not standalone and get_config("mimalloc") ~= false and XOS_COMPONENTS.mimalloc and XOS_MIMALLOC_PLATFORM then
        add_deps("mimalloc")
        add_defines("STRATA_MIMALLOC")
    end
    if zstd then
        add_defines("STRATA_HAS_ZSTD", {public = true})
        if zstd_root ~= "" then
            add_includedirs(path.join(zstd_root, "include"))
            local archive = path.join(zstd_root, "lib/libzstd.a")
            if is_plat("macosx") and os.isfile(archive) then
                add_syslinks(archive, {public = true})
            else
                add_linkdirs(path.join(zstd_root, "lib"), {public = true})
                add_links("zstd", {public = true})
            end
        elseif zstd_system then
            add_syslinks("zstd", {public = true})
        else
            add_packages("zstd", {public = true})
        end
    end
    if has_config("strata_compression") then
        if is_plat("windows") then
            add_packages("zlib", {public = true})
        else
            add_syslinks("z", {public = true})
        end
    end
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    local crypto = get_config("strata_openssl_root") or ""
    if crypto == "" and is_plat("macosx") then
        for _, root in ipairs({"/opt/homebrew/opt/openssl@3", "/usr/local/opt/openssl@3"}) do
            if os.isfile(path.join(root, "include/openssl/evp.h")) then
                crypto = root
                break
            end
        end
    end
    local protected = has_config("strata_protection") and crypto ~= ""
    if protected then
        add_defines("STRATA_HAS_OPENSSL", {public = true})
        add_includedirs(path.join(crypto, "include"))
        add_linkdirs(path.join(crypto, "lib"), {public = true})
        add_links(is_plat("windows") and "libcrypto" or "crypto", {public = true})
    end
    local fuse = get_config("strata_fuse_root") or ""
    local desktop = is_plat("linux", "windows")
    if is_plat("macosx") then
        add_files("platform/macos/host.cc")
        if has_config("strata_mount") then
            add_defines("STRATA_MACOS_MOUNT", {public = true})
            add_files("platform/macos/mount.cc", "platform/macos/nfs.cc",
                      "platform/macos/native/channel.cc", "platform/macos/native/service.cc")
            add_files("platform/macos/fskit.mm", "platform/macos/native/endpoint.mm",
                      {mxxflags = {"-fobjc-arc"}})
            add_frameworks("Foundation", {public = true})
        end
        if protected then
            add_files("platform/macos/keychain.cc")
            add_frameworks("CoreFoundation", "Security", {public = true})
            add_defines("STRATA_HAS_KEYCHAIN")
        end
    elseif is_plat("linux") then
        add_files("platform/linux/*.cc")
    elseif is_plat("windows") then
        add_files("platform/windows/*.cc|volume-file.cc")
    elseif is_plat("iphoneos", "android", "appletvos", "watchos", "applexros") then
        add_files("platform/mobile/*.cc")
    else
        add_files("platform/unsupported/*.cc")
    end
    if fuse == "" then
        if is_plat("linux") and os.isfile("/usr/include/fuse3/fuse.h") then
            fuse = "/usr"
        elseif is_plat("windows") and has_config("strata_mount") then
            add_defines("STRATA_HAS_DOKAN", {public = true})
        end
    end
    if desktop and has_config("strata_mount") and fuse ~= "" then
        add_defines("STRATA_HAS_FUSE", "_FILE_OFFSET_BITS=64")
        add_files("platform/fuse/*.cc")
        add_linkdirs(path.join(fuse, "lib"), {public = true})
        if is_plat("linux") then
            add_includedirs(path.join(fuse, "include/fuse3"))
            add_defines("FUSE_USE_VERSION=31")
            add_syslinks("fuse3", "pthread", {public = true})
        else
            add_includedirs(path.join(fuse, "inc/fuse"))
            add_defines("FUSE_USE_VERSION=29")
            add_links("winfsp-" .. (is_arch("x64", "x86_64") and "x64" or get_config("arch")), {public = true})
        end
    end
target_end()

if standalone then
    includes("../../benchmark/strata/xmake.lua")
end
