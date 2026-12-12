-- Configuration shared by the standalone Nerion module and the repository build.

option("nerion_parallel")
    set_default(true)
    set_showmenu(true)
    set_description("Use oneTBB for Nerion host scheduling. Native tracer threads can also run independently.")
option_end()

option("glm_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing GLM installation")
option_end()

option("stb_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing stb installation containing include/stb/stb_image.h")
option_end()

option("nerion_support_only")
    set_default("auto")
    set_showmenu(true)
    set_values("auto", "y", "n")
    set_description("Build the dependency-free support API. Auto selects it on non-raster targets.")
option_end()

option("nerion_backends")
    set_default("auto")
    set_showmenu(true)
    set_description("Raster backends to package: auto or a comma-separated list of metal,gles,vulkan,d3d12")
option_end()

option("angle_headers")
    set_default("")
    set_showmenu(true)
    set_description("Optional EGL/GLES headers from ANGLE or a target sysroot")
option_end()

option("gles_link")
    set_default("auto")
    set_showmenu(true)
    set_values("auto", "dynamic", "system", "angle")
    set_description("GLES provider. Auto uses Android or OHOS EGL, iOS EAGL or desktop runtime loading")
option_end()

-- Ask the target compiler so Linux cross builds inspect the target sysroot as well.
option("nerion_system_gles_headers")
    set_showmenu(false)
    if is_plat("cross", "linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "solaris") then
        add_cxxsnippets("system_gles_headers", [[
            #include <EGL/egl.h>
            #include <EGL/eglext.h>
            #include <GLES3/gl3.h>
            #include <GLES2/gl2ext.h>
            static_assert(GL_MAJOR_VERSION != 0);
        ]])
    end
option_end()

option("angle_libdir")
    set_default("")
    set_showmenu(true)
    set_description("Directory with the EGL/GLES libraries produced by an ANGLE build")
option_end()

option("angle_libs")
    set_default("EGL_static,GLESv2_static")
    set_showmenu(true)
    set_description("Comma-separated link names for ANGLE and any additional target dependencies")
option_end()

option("vulkan")
    set_default("detect")
    set_showmenu(true)
    set_values("detect", "y", "n")
    set_description("Build the raster Vulkan backend. Detect uses a configured Vulkan SDK.")
option_end()

option("tracer_webgpu")
    set_default(true)
    set_showmenu(true)
    set_description("Enable async WebGPU BVH compute on single-threaded Emscripten builds")
option_end()

option("tracer_vulkan")
    set_default("detect")
    set_showmenu(true)
    set_values("detect", "y", "n")
    set_description("Build the runtime-loaded Vulkan tracer when a compatible SDK is available")
option_end()

option("vulkan_headers")
    set_default("")
    set_showmenu(true)
    set_description("Vulkan SDK include directory, when not supplied by the platform")
option_end()

-- Target declarations cannot read files. Probe native system headers in the option check hook.
option("nerion_system_vulkan_headers")
    set_showmenu(false)
    on_check(function (option)
        import("core.project.config")
        if config.plat() ~= os.host() or config.plat() == "windows" then
            return
        end
        for _, directory in ipairs({"/usr/include", "/usr/local/include", "/opt/homebrew/include",
            "/usr/pkg/include"}) do
            local header = path.join(directory, "vulkan", "vulkan_core.h")
            if os.isfile(header) and io.readfile(header):find("VK_KHR_ray_query", 1, true) then
                option:set_value(directory)
                return
            end
        end
    end)
option_end()

option("vulkan_libdir")
    set_default("")
    set_showmenu(true)
    set_description("Vulkan SDK library directory, when not supplied by the platform")
option_end()

option("skia_root")
    set_default("")
    set_showmenu(true)
    set_description("Enable SkiaView with an existing Skia Ganesh SDK containing include/core/SkCanvas.h")
option_end()

option("skia_d3d12")
    set_default(true)
    set_showmenu(true)
    set_description("Enable D3D12 SkiaView with a Skia SDK built with Ganesh Direct3D")
option_end()

option("skia_libdir")
    set_default("")
    set_showmenu(true)
    set_description("Directory containing the Skia GPU libraries. Defaults to skia_root/lib")
option_end()

option("skia_libs")
    set_default("skia")
    set_showmenu(true)
    set_description("Comma-separated Skia libraries, including transitive static archive dependencies")
option_end()

option("bullet")
    set_default(false)
    set_showmenu(true)
    set_description("Build the optional Bullet rigid-body module")
option_end()

option("bullet_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing single-precision Bullet installation")
option_end()

option("viewer")
    set_default(false)
    set_showmenu(true)
    set_description("Build the desktop GLFW sample")
option_end()

option("glfw_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing installation of GLFW for the sample")
option_end()

option("oidn_root")
    set_default("")
    set_showmenu(true)
    set_description("Enable Nerion tracer denoising with an Open Image Denoise 2 SDK prefix")
option_end()

option("cuda_root")
    set_default("")
    set_showmenu(true)
    set_description("Build the Nerion CUDA tracer with a CUDA Toolkit 11.2+ installation")
option_end()
