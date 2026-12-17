local active = TURBO_SHAPE_ENABLED

local function register(name, requirements, test)
    if test and not has_config("turbo_shape_tests") then
        return
    end
    if not test and not has_config("turbo_shape_benchmarks") then
        return
    end
    for _, component in ipairs(requirements) do
        if not active[component] then
            return
        end
    end

    target("ts-" .. name)
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps(requirements[1] == "uv_unfold" and "ts-uv-unfold" or "turbo-shape")
        add_files(name .. ".cc")
        if test then
            add_tests(name, {timeout = 120})
        end
    target_end()
end

register("parallel-test", {"base"}, true)
register("mesh-3d-test", {"base"}, true)
register("mesh-3d-creased-normals-test", {"base"}, true)
register("tessellation-test", {"tessellation"}, true)
register("direct-triangulation-test", {"soup"}, true)
register("soup-integrity-test", {"soup"}, true)
register("soup-io-test", {"soup"}, true)
register("surface-history-test", {"surface"}, true)
register("surface-operators-test", {"surface"}, true)
register("surface-smoothing-test", {"surface"}, true)
register("surface-deformation-test", {"surface"}, true)
register("bridge-loops-test", {"surface"}, true)
register("crease-test", {"surface"}, true)
register("subdivision-uv-test", {"subdivision", "soup"}, true)
register("surface-intersections-test", {"surface"}, true)
register("doctor-test", {"surface"}, true)
register("face-offset-test", {"surface"}, true)
register("modifier-stack-test", {"modifier"}, true)
register("shrink-wrap-test", {"surface", "bvh"}, true)
register("surface-bevel-test", {"surface"}, true)
register("surface-version-test", {"surface"}, true)
register("sculpter-test", {"sculpter"}, true)
register("merge-test", {"surface"}, true)
register("lathe-test", {"lathe", "surface", "convert"}, true)
register("cube-edit", {"soup", "surface", "convert"}, true)
register("storage-test", {"soup", "surface"}, true)
register("spatial-test", {"bvh"}, true)
register("boolean-test", {"boolean"}, true)
register("boolean-corpus", {"boolean", "surface", "convert"}, true)
register("remesh-test", {"tris", "boolean"}, true)
register("tris-manifold-test", {"tris"}, true)
register("print-repair-test", {"tris", "convert"}, true)
register("pipeline-test", {"tris", "boolean", "convert", "subdivision", "voxels", "uv_unfold"}, true)
register("uv-test", {"uv_unfold"}, true)
register("uv-corpus", {"uv_unfold"}, true)

register("surface-perf", {"surface"}, false)
register("doctor-perf", {"surface"}, false)
register("doctor-stress", {"surface"}, false)
register("doctor-matrix", {"surface"}, false)
register("doctor-combined", {"surface"}, false)
register("tris-combined", {"tris"}, false)
register("surface-modifier-perf", {"surface"}, false)
register("surface-modifier-corpus", {"surface"}, false)
register("modifier-stack-perf", {"modifier"}, false)
register("polygon-perf", {"soup"}, false)
register("sculpter-perf", {"sculpter"}, false)
register("boolean-bench", {"boolean"}, false)
register("boolean-stress", {"boolean", "surface", "convert"}, false)
register("boolean-speed", {"boolean"}, false)
register("uv-bench", {"uv_unfold"}, false)
register("subdivision-test", {"subdivision"}, true)
register("subdivision-corpus", {"subdivision"}, false)
register("subdivision-speed", {"subdivision"}, false)
register("tessellation-corpus", {"soup"}, false)
register("voxel-corpus", {"voxels"}, false)
