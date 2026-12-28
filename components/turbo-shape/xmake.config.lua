-- Build defaults shared by the standalone kernel and the repository build.
-- Override one setting with xmake f --turbo_shape_<name>=y/n.
-- An unavailable prerequisite disables its dependents. Adapters require both endpoints.
TURBO_SHAPE_COMPONENTS = {
    base         = true, -- Math, containers, COW, graph and parallel primitives
    solid        = true, -- Parametric curves and surfaces, requires base
    tessellation = true, -- Requires base
    bvh          = true, -- Requires base, includes convex hull and surface projection
    occlusion    = true, -- Requires base, packed visibility and picking BVH
    boolean      = true, -- Requires bvh and tessellation, includes surface/boolean with surface
    subdivision  = true, -- Requires base
    surface      = true, -- Requires tessellation
    modifier     = true, -- Non-destructive modifier stack, requires surface
    sculpter     = true, -- Brush strokes, local refinement and history, requires surface
    soup         = true, -- Requires tessellation
    skin         = true, -- Skeleton to closed polygon mesh, requires soup
    rig          = true, -- Skeletal deformation and editable mesh bindings, requires soup
    lathe        = true, -- Requires soup
    voxels       = true, -- Requires tessellation
    tris         = true, -- Requires soup and surface, quad remeshing also requires bvh
    convert      = true, -- Only conversions between enabled representations
    uv_unfold    = true, -- Independent Eigen-only UV solver
    scripter     = false, -- Optional Python bindings through interpreter-py, requires base
}

TURBO_SHAPE_OPTIONS = {
    soup_assist = true, -- Optional interactive repair sessions, requires soup
    threads    = true, -- Use C++ workers, otherwise execute serially
    tests      = true, -- Register regression tests for enabled components
    benchmarks = true, -- Register performance and extended reference targets
}
