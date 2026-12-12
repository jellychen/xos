-- Master switch for all Picasso GPU sources and SDK dependencies.
XOS_PICASSO_ENABLE_XPU = true

-- A true backend participates when the target platform and SDK support it.
XOS_PICASSO_XPU_BACKENDS = {
    metal  = true,
    gles   = true,
    vulkan = true,
    d3d12  = true,
}

-- Use only the current context's external function resolver by default.
XOS_PICASSO_GLES_LINK = false
