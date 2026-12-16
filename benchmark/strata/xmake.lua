for _, name in ipairs({"fanout", "pressure", "references", "publication", "lineage-graph", "lineage", "doctor", "compact-read", "compact-history", "compact-crash", "reclaim-space", "workspace-perf", "workspace-crash", "workspaces", "alignment", "acceleration", "lifecycle", "drive", "retention-crash", "forest", "daily", "branch-large", "merge-tree", "branch-stress", "branches", "packed", "media", "media-io", "compression", "create", "restore", "slices", "tests", "mapping", "log", "grouped", "resize", "faults", "receipt", "interrupt", "stress", "wal", "wal-perf", "sync", "bulk", "foreground", "database", "dev", "dev-cxx", "recovery", "versions", "checkout", "perf", "metadata", "reopen", "scale", "paths", "edit", "writeback", "macos"}) do
    local test = name == "pressure" or name == "references" or name == "publication" or name == "lineage-graph" or name == "lineage" or name == "doctor" or name == "compact-read" or name == "workspaces" or name == "acceleration" or name == "lifecycle" or name == "drive" or name == "branches" or name == "packed" or name == "wal" or name == "slices" or name == "restore" or name == "create" or name == "mapping" or name == "log" or name == "grouped" or name == "tests" or name == "database" or name == "dev" or name == "dev-cxx" or name == "recovery" or name == "versions"
    local enabled = has_config(test and "strata_tests" or "strata_perf")
    local posix = name == "media-io" or name == "media" or name == "compact-history" or name == "compact-crash" or name == "reclaim-space" or name == "workspace-crash" or name == "retention-crash" or name == "compression" or name == "receipt" or name == "wal-perf" or name == "sync" or name == "bulk" or name == "interrupt" or name == "faults" or name == "stress" or name == "foreground" or name == "resize" or name == "perf" or name == "reopen" or name == "paths" or name == "edit"
    if name == "drive" or name == "restore" or name == "create" or name == "versions" or name == "checkout" or name == "resize" or name == "stress" or name == "interrupt" or name == "faults" or name == "receipt" then
        enabled = enabled and has_config("strata_history")
    end
    if name == "branches" or name == "merge-tree" or name == "branch-stress" or name == "branch-large" or name == "daily" or name == "forest" or name == "retention-crash" then
        enabled = enabled and has_config("strata_history")
    end
    if name == "compact-read" then
        enabled = enabled and not has_config("strata_sqlite")
    end
    if name == "media-io" or name == "media" or name == "fanout" or name == "pressure" or name == "references" or name == "publication" or name == "lineage-graph" or name == "lineage" or name == "doctor" or name == "compact-read" or name == "packed" or name == "workspaces" or name == "workspace-crash" or name == "workspace-perf" or name == "reclaim-space" or name == "compact-history" or name == "compact-crash" then
        enabled = enabled and has_config("strata_metadata") and has_config("strata_history")
    end
    if name == "slices" then
        enabled = enabled and has_config("strata_cache") and has_config("strata_history")
    end
    if name == "alignment" or name == "log" or name == "wal" or name == "wal-perf" or name == "faults" then
        enabled = enabled and has_config("strata_metadata")
    end
    if name == "macos" then
        test = true
        enabled = has_config("strata_tests") and is_plat("macosx") and has_config("strata_mount")
    end
    if has_config("strata_fault_sites") and name ~= "faults" then
        enabled = false
    end
    if enabled and (not posix or is_plat("macosx", "linux")) then
        target("strata_" .. name)
            set_kind("binary")
            set_languages("cxx20")
            set_exceptions("no-cxx")
            add_deps("strata")
            add_files(name .. ".cc")
            if name == "drive" and not is_plat("windows") then
                add_files("../../components/strata/platform/windows/drive.cc")
            end
            if has_config("strata_fault_sites") then
                add_defines("STRATA_FAULT_SITES")
                add_files("fault-sites.cc")
            end
            if name == "receipt" or name == "compact-history" or name == "compact-crash" or ((name == "pressure" or name == "references" or name == "doctor" or name == "branches") and is_plat("macosx", "linux")) then
                add_files("receipt-io.cc")
            end
            if (name == "pressure" or name == "references" or name == "publication" or name == "lineage" or name == "doctor" or name == "tests" or name == "wal" or name == "branches") and is_plat("macosx", "linux") then
                add_defines("STRATA_TEST_FORK")
            end
            if test then
                add_tests("default")
                if name == "references" then
                    add_tests("race", {runargs = {"race", "4", "2"}})
                end
                if name == "lineage-graph" then
                    add_tests("layers", {runargs = {"layers", "3"}})
                end
            end
        target_end()
    end
end

if is_plat("windows") and has_config("strata_mount") and (get_config("strata_fuse_root") or "") == "" then
    target("strata_windows_drive")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("no-cxx")
        add_deps("strata")
        add_files("windows-drive.cc")
        add_ldflags("-municode", {tools = {"gxx", "clangxx"}})
    target_end()
end

if is_plat("macosx") and has_config("strata_mount") then
    if has_config("strata_metadata") and has_config("strata_perf") and has_config("strata_history") then
        -- Explicit target for a macOS 26 SDK. Older SDKs can still build NFS.
        target("strata_fskit_callbacks")
            set_kind("binary")
            set_default(false)
            set_languages("cxx20")
            set_exceptions("no-cxx")
            add_deps("strata")
            local native = "../../components/strata/platform/macos/native/"
            add_files(native .. "client.cc")
            add_files("fskit-callbacks.mm", native .. "extension/*.mm")
            add_mxxflags("-fobjc-arc", "-mmacosx-version-min=26.0", "-Werror=protocol", {force = true})
            add_ldflags("-mmacosx-version-min=26.0", {force = true})
            add_frameworks("FSKit", "Foundation")
        target_end()
        target("strata_mount_copy")
            set_kind("binary")
            set_default(false)
            set_languages("cxx20")
            set_exceptions("no-cxx")
            add_deps("strata")
            add_files("mount-copy.cc", "../../components/strata/platform/macos/native/client.cc")
        target_end()
    end
    target("strata_mount_session")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("no-cxx")
        add_deps("strata")
        add_files("mount-session.cc")
    target_end()
    target("strata_mount_folder")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("no-cxx")
        add_deps("strata")
        add_files("mount-folder.cc")
    target_end()
end
