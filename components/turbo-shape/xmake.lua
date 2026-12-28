local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("turbo-shape")
    if os.isfile(path.join(os.scriptdir(), "../../common/build-options.lua")) then
        includes("../../common/build-options.lua")
    end
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    if os.isfile(path.join(os.scriptdir(), "../interpreter-py/options.lua")) then
        includes("../interpreter-py/options.lua")
    end
end

includes("xmake.config.lua")

local function register_options(settings)
    for name, enabled in pairs(settings) do
        option("turbo_shape_" .. name)
            set_default(enabled)
            set_showmenu(true)
            set_description("Enable turbo-shape " .. name)
        option_end()
    end
end

register_options(TURBO_SHAPE_COMPONENTS)
register_options(TURBO_SHAPE_OPTIONS)

-- Resolve dependencies once. The benchmark script consumes this same table.
local enabled = {}
for name, _ in pairs(TURBO_SHAPE_COMPONENTS) do
    enabled[name] = has_config("turbo_shape_" .. name)
end

enabled.solid = enabled.solid and enabled.base
enabled.tessellation = enabled.tessellation and enabled.base
enabled.bvh = enabled.bvh and enabled.base
enabled.occlusion = enabled.occlusion and enabled.base
enabled.boolean = enabled.boolean and enabled.bvh and enabled.tessellation
enabled.subdivision = enabled.subdivision and enabled.base
enabled.soup = enabled.soup and enabled.tessellation
enabled.skin = enabled.skin and enabled.soup
enabled.rig = enabled.rig and enabled.soup
enabled.lathe = enabled.lathe and enabled.soup
enabled.surface = enabled.surface and enabled.tessellation
enabled.modifier = enabled.modifier and enabled.surface
enabled.sculpter = enabled.sculpter and enabled.surface
enabled.voxels = enabled.voxels and enabled.tessellation
enabled.tris = enabled.tris and enabled.soup and enabled.surface
enabled.scripter = enabled.scripter and enabled.base
enabled.convert = enabled.convert and
    (enabled.bvh or (enabled.surface and enabled.soup) or
     (enabled.voxels and (enabled.surface or enabled.soup)))
TURBO_SHAPE_ENABLED = enabled

-- The combined build may already have registered this target. The kernel-only
-- profile skips the repository's normal component list.
if enabled.scripter then
    if get_config("interpreter_py") == false or
        (XOS_COMPONENTS and not XOS_COMPONENTS["interpreter-py"]) then
        raise("--turbo_shape_scripter=y requires interpreter-py")
    end
    if standalone or has_config("turbo_shape_only") or not has_config("interpreter_py") then
        includes("../interpreter-py/xmake.lua")
    end
end

if enabled.uv_unfold or enabled.surface or enabled.rig then
    add_requires("eigen 3.4.0")
end
if enabled.uv_unfold then
    includes("unfold/xmake.lua")
end

-- A disabled adapter must leave no references in a force-loaded static library.
local function exclude_unavailable(files, available)
    if not available then
        remove_files(files)
    end
end

local function add_conversions()
    local owners = {
        ["csg-polygon"]  = "boolean",
        ["surface-mesh"] = "surface",
        mesh             = "surface",
        convex           = "bvh",
        bvh              = "bvh",
        soup             = "soup",
        voxel            = "voxels",
        voxels           = "voxels",
    }
    for _, file in ipairs(os.files(path.join(os.scriptdir(), "convert/*.cc"))) do
        local source, destination = path.basename(file):match("^(.+)%-to%-(.+)$")
        if not owners[source] or not owners[destination] then
            raise("Missing turbo-shape conversion endpoints for " .. file)
        end
        if enabled[owners[source]] and enabled[owners[destination]] then
            add_files(file)
        end
    end
end

-- A kernel-only build needs just Common's synchronous range dispatcher.
-- Other builds share the Common target already configured by the application.
local solid_tbb = enabled.solid and has_config("turbo_shape_threads") and has_config("common_onetbb")
local isolated = standalone or has_config("turbo_shape_only") or
    not (XOS_COMPONENTS and XOS_COMPONENTS.common) or get_config("common") == false
if solid_tbb and isolated then
    local sdk = get_config("tbb_root") or ""
    if sdk == "" then
        add_requires("tbb 2022.1.0")
    end
    target("ts-solid-threading")
        set_kind("static")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_files("../../common/threading/parallel.cc")
        add_defines("COMMON_HAS_ONETBB")
        if sdk == "" then
            add_packages("tbb", {public = true})
            on_load(function (target)
                local package = target:pkg("tbb")
                if package and package:enabled() and not target:is_plat("windows", "mingw") then
                    target:add("rpathdirs", path.join(package:get("installdir"), "lib"),
                               {interface = true})
                end
            end)
        else
            local lib = path.join(sdk, "lib")
            add_sysincludedirs(path.join(sdk, "include"))
            add_linkdirs(lib, {public = true})
            if is_plat("windows", "mingw") then
                add_defines("__TBB_NO_IMPLICIT_LINKAGE")
            else
                add_rpathdirs(lib, {public = true})
            end
            local tbb12 = os.isfile(path.join(lib, "tbb12.lib")) or os.isfile(path.join(lib, "libtbb12.dll.a"))
            add_links(tbb12 and "tbb12" or "tbb", {public = true})
        end
    target_end()
end

if enabled.base then
    add_requires("glm 1.0.3", {configs = {header_only = true}})

    target("turbo-shape")
        set_kind("static")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_packages("glm", {public = true})
        add_includedirs(".", {public = true})
        add_defines("GLM_ENABLE_EXPERIMENTAL", {public = true})
        if solid_tbb then
            add_defines("TS_SOLID_ONETBB=1")
            add_includedirs("../..")
            add_deps(isolated and "ts-solid-threading" or "common")
        end

        if enabled.surface then
            add_packages("eigen", {public = true})
        elseif enabled.rig then
            add_packages("eigen")
        end
        if enabled.uv_unfold then
            add_deps("ts-uv-unfold", {public = true})
        end
        if not has_config("turbo_shape_threads") then
            add_defines("TS_SERIAL=1", "EIGEN_DONT_PARALLELIZE=1", {public = true})
        end

        for name, active in pairs(enabled) do
            if active then
                add_defines("TS_HAS_" .. name:upper() .. "=1", {public = true})
                if name ~= "convert" and name ~= "uv_unfold" and name ~= "modifier"
                    and name ~= "scripter" then
                    add_files(name .. "/**.cc")
                end
                if enabled.scripter and name ~= "solid" and name ~= "occlusion"
                    and name ~= "skin" and name ~= "rig" then
                    local binding = name == "uv_unfold" and "unfold" or name
                    add_files("scripter/" .. binding .. "*.cc")
                end
            end
        end

        if enabled.scripter then
            add_deps("interpreter-py", {public = true})
        end
        if enabled.convert then
            add_conversions()
        end
        exclude_unavailable("base/io/mesh/**.cc", enabled.soup or enabled.solid)
        exclude_unavailable("solid/mesh/manifold-soup.cc", enabled.soup)
        if enabled.subdivision then
            exclude_unavailable("subdivision/soup-topology.cc", enabled.soup)
        end
        if enabled.rig then
            exclude_unavailable("rig/transfer/surface-edit.cc", enabled.surface)
        end
        if enabled.surface then
            exclude_unavailable("surface/modifier/**.cc", enabled.modifier)
            exclude_unavailable("surface/boolean/**.cc", enabled.boolean)
            exclude_unavailable("surface/operator/vertex/op-weld.cc", enabled.soup and enabled.convert)
            exclude_unavailable("surface/operator/deformation/op-convex-hull.cc", enabled.bvh)
        end
        if enabled.sculpter then
            exclude_unavailable("sculpter/adapter/soup.cc", enabled.soup)
            exclude_unavailable("sculpter/adapter/rebuild.cc", enabled.soup and enabled.voxels and enabled.convert)
            exclude_unavailable("sculpter/adapter/voxel.cc", enabled.voxels and enabled.convert and enabled.bvh)
        end
        if enabled.soup then
            if has_config("turbo_shape_soup_assist") then
                add_defines("TS_HAS_SOUP_ASSIST=1", {public = true})
            else
                remove_files("soup/doctor/assist/**.cc")
            end
            exclude_unavailable("soup/boolean/*.cc", enabled.boolean)
            exclude_unavailable("soup/modifier/op-convex-hull.cc", enabled.bvh)
            exclude_unavailable("soup/parameterization/uv-accurate.cc", enabled.uv_unfold)
            exclude_unavailable("soup/remesher/sparse-voxels.cc", enabled.voxels)
            exclude_unavailable("soup/subdivision/subdivision.cc", enabled.subdivision)
            exclude_unavailable("soup/renderable-processor/subdivision-arena.cc", enabled.subdivision)
            exclude_unavailable("soup/repairman/repairman.cc", enabled.surface)
            exclude_unavailable("soup/repairman/repair-projection.cc", enabled.boolean)
            exclude_unavailable("soup/repairman/exterior-shell.cc", enabled.boolean)
            exclude_unavailable("soup/repairman/shell-projection.cc", enabled.boolean)
        end
        if enabled.voxels then
            exclude_unavailable("voxels/voxels-soup-builder.cc", enabled.soup)
        end
        if enabled.tris then
            exclude_unavailable("tris/quad*.cc", enabled.bvh)
            exclude_unavailable("tris/repair-3pr*.cc", enabled.convert)
        end
    target_end()
end

if standalone and os.isfile("../../benchmark/turbo-shape/xmake.lua") then
    includes("../../benchmark/turbo-shape/xmake.lua")
end
