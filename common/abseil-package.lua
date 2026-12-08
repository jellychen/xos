-- Imports the upstream Abseil installation for xmake and the Common SDK.
local version = "20260817"
local components = {
    "any_invocable", "btree", "chunked_queue", "cleanup", "cord", "crc32c", "fixed_array",
    "flat_hash_map", "flat_hash_set", "function_ref", "inlined_vector", "int128",
    "linked_hash_map", "linked_hash_set", "node_hash_map", "node_hash_set",
    "random_random", "source_location", "span", "statusor", "str_format", "strings",
    "synchronization", "time"
}

option("abseil_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing Abseil 20260817 installation for the target platform")
option_end()

package("xos_abseil")
    set_description("External Abseil C++ library")
    set_homepage("https://abseil.io/")
    set_license("Apache-2.0")
    add_configs("root", {description = "Abseil installation prefix", default = "", type = "string"})
    on_load(function (package)
        if package:is_plat("windows", "mingw") then
            package:add("syslinks", "advapi32", "bcrypt", "dbghelp")
        elseif package:is_plat("linux", "bsd") then
            package:add("syslinks", "pthread")
        elseif package:is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros") then
            package:add("frameworks", "CoreFoundation")
        end
    end)
    on_fetch(function (package)
        import("lib.detect.find_package")
        import("core.base.graph")

        local root = package:config("root")
        if root == "" then
            assert(not package:is_cross(),
                "For a cross build, set --abseil_root to the target platform's Abseil installation")
            local package_info = find_package("cmake::absl", {
                require_version = version,
                configs = {search_mode = "config", link_libraries = {"absl::strings"}}
            })
            if package_info then
                for _, directory in ipairs(package_info.includedirs or {}) do
                    if os.isfile(path.join(directory, "absl/base/config.h")) then
                        root = path.directory(directory)
                        break
                    end
                end
            end
        end
        assert(root ~= "" and os.isfile(path.join(root, "include/absl/base/config.h")),
            "Install Abseil " .. version .. " or configure --abseil_root=<installation-prefix>")

        local metadata_dir
        for _, pattern in ipairs({"lib/pkgconfig", "lib64/pkgconfig", "lib/*/pkgconfig"}) do
            for _, directory in ipairs(os.dirs(path.join(root, pattern))) do
                if os.isfile(path.join(directory, "absl_config.pc")) then
                    metadata_dir = directory
                    break
                end
            end
            if metadata_dir then
                break
            end
        end
        assert(metadata_dir, "Abseil installation is missing its pkg-config metadata")

        -- Read Abseil's generated dependency graph to preserve static library link order.
        local dependencies = graph.new(true)
        local libraries = {}
        local function read_component(name)
            if libraries[name] then
                return
            end
            local file = path.join(metadata_dir, name .. ".pc")
            assert(os.isfile(file), "Abseil installation is missing " .. name)
            local metadata = "\n" .. io.readfile(file)
            assert(metadata:match("\nVersion:[ \t]+([^\r\n]+)") == version,
                "Common requires Abseil " .. version)
            local links = {}
            libraries[name] = links
            dependencies:add_vertex(name)
            for link in (metadata:match("\nLibs:[^\r\n]*") or ""):gmatch("%-l([%w_]+)") do
                table.insert(links, link)
            end
            for dependency in (metadata:match("\nRequires:[^\r\n]*") or ""):gmatch("absl_[%w_]+") do
                if dependency ~= name then
                    read_component(dependency)
                    dependencies:add_edge(name, dependency)
                end
            end
        end
        for _, component in ipairs(components) do
            read_component("absl_" .. component)
        end

        local links = {}
        for _, name in ipairs(dependencies:topological_sort()) do
            table.join2(links, libraries[name])
        end
        local libdir = path.directory(metadata_dir)
        return {includedirs = {path.join(root, "include")}, linkdirs = {libdir},
            links = table.unique(links), version = version}
    end)
package_end()

-- Fetch the explicit target prefix for cross builds as well as native builds.
add_requires("xos_abseil", {system = false, configs = {root = get_config("abseil_root") or ""}})
