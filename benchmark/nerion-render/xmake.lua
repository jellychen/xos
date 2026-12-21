if not is_plat("wasm") then
    target("nerion_render_modes")
        set_kind("binary")
        set_default(false)
        add_deps("nerion-render")
        add_files("feature-modes.cc")
        add_tests("nerion-render-modes")
        before_build(function (target)
            -- An archive can link without pulling unused objects. Check the actual
            -- compilation inputs as well as the executable's public entry points.
            local library = target:dep("nerion-render")
            local defines = library:get("defines") or {}
            local raster = not table.contains(defines, "NXR_RENDER_DISABLE_REALTIME")
            local tracing = not table.contains(defines, "NXR_RENDER_DISABLE_PATH_TRACING")
            for _, source in ipairs(library:sourcefiles()) do
                local name = path.relative(path.absolute(source), library:scriptdir()):gsub("\\", "/")
                if not raster and (name:match("^adapter/") or name:match("^compositor/") or
                    name:match("^postprocess/pass/") or name == "postprocess/stack.cc" or
                    name == "isolated.cc" or name == "viewport-renderer.cc") then
                    raise("Realtime rendering is disabled but %s is still compiled", name)
                end
                if not tracing and (name:match("^tracer/") or name == "renderer.cc") then
                    raise("Path tracing is disabled but %s is still compiled", name)
                end
            end
        end)
    target_end()
end

-- The comparison harness switches between both renderers in a single scene.
if not NXR_RENDER_FEATURES.realtime or not NXR_RENDER_FEATURES.path_tracing then
    return
end

if is_plat("wasm") then
    if has_config("tracer_webgpu") then
        target("nerion_render_webgpu")
            set_kind("binary")
            set_default(false)
            add_deps("nerion-render")
            add_files("webgpu.cc")
            set_filename("nerion_render_webgpu.js")
            add_ldflags("-sALLOW_MEMORY_GROWTH", "-sEXIT_RUNTIME", {force = true})
        target_end()
    end
    return
end

target("nerion_render_tests")
    set_kind("binary")
    set_default(false)
    add_deps("nerion-render")
    add_files("render-tests.cc", "operators.cc", "pattern-cases.cc", "node-audit.cc", "reference/packet.cc", "reference/render.cc")
    add_defines('NXR_RENDER_WORKER="' .. path.join(os.scriptdir(), "reference/render.py"):gsub("\\", "/") .. '"')
    add_defines('NXR_RENDER_ASSETS="' .. path.join(os.scriptdir(), "../tests/assets"):gsub("\\", "/") .. '"')
    add_tests("nerion-render")
target_end()

target("nerion_render_performance")
    set_kind("binary")
    set_default(false)
    add_deps("nerion-render")
    add_files("performance.cc", "reference/packet.cc")
target_end()
