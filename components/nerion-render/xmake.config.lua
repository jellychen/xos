-- Set a feature to false to exclude it from the Nerion Render build.
-- External SDKs and platform support are selected by the existing xmake options.
NXR_RENDER_FEATURES = {
    realtime     = true, -- Real-time raster rendering and presentation, including WebGPU
    path_tracing = true, -- CPU and GPU path tracers, hardware ray tracing and denoising
    gltf         = true, -- JSON glTF scene files
    glb          = true, -- Binary glTF scene files
    fbx          = true, -- FBX scene files
    obj          = true, -- Wavefront OBJ and MTL
    gaussian     = true, -- Gaussian PLY, SPLAT and 3DGS imports
    meshopt      = true, -- Meshopt-compressed glTF buffers
    d3d12        = true, -- Native Windows Direct3D 12 raster backend
    metal        = true, -- Metal raster backend
    gles         = true, -- System EGL/GLES, native iOS EAGL or ANGLE
    vulkan       = true, -- Vulkan raster backend
    parallel     = true, -- oneTBB scene preparation
    oidn         = true, -- Optional Open Image Denoise SDK for the path tracer
}
