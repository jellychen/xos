-- Check the primary V8 link input before enabling any V8-dependent targets.
local function has_v8_library(sdk)
    local name = (get_config("interpreter_v8_libs") or "v8_monolith"):split(",")[1]
    if not name or name == "" then
        return false
    end
    if is_plat("windows") then
        return os.isfile(path.join(sdk, "lib", name .. ".lib"))
    end
    local base = path.join(sdk, "lib", "lib" .. name)
    return os.isfile(base .. ".a") or os.isfile(base .. (is_plat("macosx") and ".dylib" or ".so"))
end

-- Both engines use the same optional WebSocket transport.
local function resolve_transport(build)
    local civetweb = get_config("interpreter_civetweb_root") or ""
    if build.inspector and civetweb ~= "" then
        build.inspector = os.isfile(path.join(civetweb, "include/civetweb.h")) and
            os.isdir(path.join(civetweb, "lib"))
        build.civetweb = build.inspector and civetweb or nil
    end
    return build
end

-- Resolve the engine and Inspector before declaring any SDK dependencies.
function xos_interpreter_target(system, has_val)
    local build = {system = system, native = false, inspector = false}
    if not has_val or has_config("interpreter_stub") then
        return build
    end
    if get_config("interpreter_engine") == "quickjs" then
        local root = get_config("interpreter_quickjs_root") or ""
        if root ~= "" then
            local lib = path.join(root, "lib")
            if os.isfile(path.join(root, "include/quickjs.h")) and
               (os.isfile(path.join(lib, "libqjs.a")) or os.isfile(path.join(lib, "qjs.lib"))) then
                build.quickjs_sdk = root
                build.native = true
            end
        elseif is_plat("windows", "macosx", "linux") then
            build.quickjs_source = true
            build.native = true
            build.inspector = true
        end
        build.quickjs = build.native
        return resolve_transport(build)
    end
    if not is_plat("windows", "macosx", "linux") then
        return build
    end

    local sdk = get_config("interpreter_v8_root") or ""
    if sdk ~= "" then
        if os.isfile(path.join(sdk, "include/v8.h")) and
           os.isfile(path.join(sdk, "include/libplatform/libplatform.h")) and
           has_v8_library(sdk) then
            build.sdk = sdk
        end
    elseif is_plat("macosx") then
        local prefix = is_arch("arm64") and "/opt/homebrew" or "/usr/local"
        local node = path.join(prefix, "opt/node")
        local include = path.join(node, "include/node")
        local libraries = os.files(path.join(node, "lib/libnode.*.dylib"))
        if #libraries == 1 and os.isfile(path.join(include, "v8.h")) and
           os.isfile(path.join(include, "config.gypi")) then
            build.node_include = include
            build.node_library = libraries[1]
        end
    elseif not is_arch("arm64", "aarch64", "arm64ec") then
        -- The pinned desktop package requires a separate SDK for ARM64.
        build.package = true
    end
    build.native = build.sdk ~= nil or build.node_include ~= nil or build.package == true
    if not build.native then
        return build
    end

    local headers = get_config("interpreter_inspector_headers") or ""
    local include = build.sdk and path.join(build.sdk, "include") or build.node_include
    if headers ~= "" then
        build.inspector = os.isfile(path.join(headers, "v8-inspector.h"))
        build.inspector_headers = build.inspector and headers or nil
    else
        build.inspector = build.package == true or
            (include ~= nil and os.isfile(path.join(include, "v8-inspector.h")))
    end

    return resolve_transport(build)
end
