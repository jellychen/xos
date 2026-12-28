-- Set a feature to false to exclude it from the Nerion build.
-- External SDKs and platform support are selected by the existing xmake options.
NXR_FEATURES = {
    gltf         = true, -- JSON glTF scene files
    glb          = true, -- Binary glTF scene files
    fbx          = true, -- FBX scene files
    cad          = true, -- Turbo Shape STEP, IGES and spline profiles
    obj          = true, -- Wavefront OBJ and MTL
    gaussian     = true, -- Gaussian PLY, SPLAT and 3DGS imports
    draco        = true, -- Draco-compressed glTF geometry
    meshopt      = true, -- Meshopt-compressed glTF buffers
    webp         = true, -- WebP texture decoder
    avif         = true, -- AVIF texture decoder
    ktx2         = true, -- Basis and Zstandard KTX2 textures
    d3d12        = true, -- Native Windows Direct3D 12 raster backend
    metal        = true, -- Metal raster backend
    gles         = true, -- System EGL/GLES, native iOS EAGL or ANGLE
    vulkan       = true, -- Vulkan raster backend
    skia         = true, -- Skia Ganesh-backed views
    jolt         = true, -- Jolt Physics
    parallel     = true, -- oneTBB scene preparation
    path_tracing = true, -- Offline path tracer and its platform adapters
    oidn         = true, -- Optional Open Image Denoise SDK for the path tracer
}
