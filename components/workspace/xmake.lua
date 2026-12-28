local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("workspace")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    includes("../../common/build-options.lua")
    includes("../../common/xmake.lua")
end

target("workspace")
    set_kind("static")
    set_languages("cxx20")
    add_deps("common", {public = true})
    add_includedirs("../..", {public = true})
    add_headerfiles("(workspace.h)", "(batch-report.h)",
        "(batch-request.h)",
        "(directory-stats.h)",
        "(directory-tree.h)",
        "(file-info.h)",
        "(search-options.h)",
        "(batch-item.h)", {prefixdir = "components/workspace"})
    add_files("workspace.cc", "path.cc", "search.cc", "stream.cc", "transfer.cc")
    -- The same target classification controls the Common file backend and workspace metadata.
    local system = XOS_COMMON_PLATFORM.system
    if XOS_COMMON_PLATFORM.windows then
        add_files("platform/windows/native.cc")
    elseif XOS_COMMON_PLATFORM.posix then
        add_files("platform/posix/native.cc")
        if XOS_COMMON_PLATFORM.apple then
            add_files("platform/macos/native.cc")
        elseif system == "linux" or system == "android" then
            add_files("platform/linux/native.cc")
        else
            add_files("platform/posix/attributes.cc")
        end
    else
        add_files("platform/generic/native.cc")
    end
    before_build(function (target)
        -- Standalone builds place object dependency files directly in this directory.
        os.mkdir(target:dependir())
    end)
target_end()

if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/workspace/xmake.lua")) then
    includes("../../benchmark/workspace/xmake.lua")
end
