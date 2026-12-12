includes("../xmake.config.lua")

for name, enabled in pairs(XOS_PICASSO_XPU_BACKENDS) do
    option("picasso_xpu_" .. name)
        set_default(enabled)
        set_showmenu(true)
        set_description("Compile the native " .. name .. " backend")
    option_end()
end

option("picasso_xpu")
    set_default(XOS_PICASSO_ENABLE_XPU)
    set_showmenu(true)
    set_description("Enable GPU backends in Picasso")
option_end()

for _, entry in ipairs({
    {"only", false, "Build only Picasso XPU and its prerequisites"},
    {"include", "", "Optional GPU SDK include directory"},
    {"libdir", "", "Optional GPU SDK library directory"},
    {"cairo", "", "Optional Cairo installation prefix for CPU comparisons"},
    {"reference", "", "Optional Graphite tree for the comparison benchmark"},
}) do
    option("picasso_xpu_" .. entry[1])
        set_default(entry[2])
        set_showmenu(true)
        set_description(entry[3])
    option_end()
end

option("picasso_xpu_gles_link")
    set_default(XOS_PICASSO_GLES_LINK)
    set_showmenu(true)
    set_description("Allow direct GLES symbols in addition to a host resolver")
option_end()

XOS_PICASSO_XPU = {available = false}
if not has_config("picasso_xpu") then
    return
end

-- Probe optional SDKs with the target compiler, including cross-compiler sysroots.
local include = get_config("picasso_xpu_include") or ""
local libdir = get_config("picasso_xpu_libdir") or ""
local windows = is_plat("windows")
local mobile_apple = is_plat("iphoneos", "appletvos")
local probes = {"gles", "vulkan", "egl"}
if windows then
    table.insert(probes, "d3d12")
end
for _, name in ipairs(probes) do
    option("picasso_xpu_has_" .. name)
        set_showmenu(false)
        if include ~= "" then
            add_includedirs(include)
        end
        if libdir ~= "" then
            add_linkdirs(libdir)
        end
        if name == "vulkan" then
            add_links(windows and "vulkan-1" or "vulkan")
            add_cxxsnippets("vulkan_sdk", [[
                #include <vulkan/vulkan.hpp>
                int main() { return vkGetInstanceProcAddr(nullptr, "vkCreateInstance") == nullptr; }
            ]])
        elseif name == "d3d12" then
            add_links("d3d12", "dxgi", "d3dcompiler")
            add_cxxsnippets("d3d12_sdk", [[
                #include <windows.h>
                #include <d3d12.h>
                #include <d3dcompiler.h>
                #include <wrl/client.h>
                int main() { return sizeof(D3D12_GRAPHICS_PIPELINE_STATE_DESC) == 0; }
            ]])
        elseif name == "egl" then
            add_links("EGL")
            add_cxxsnippets("egl_host", [[
                #include <EGL/egl.h>
                int main() { return eglGetCurrentContext() == EGL_NO_CONTEXT; }
            ]])
        else
            if has_config("picasso_xpu_gles_link") then
                if mobile_apple then
                    add_frameworks("OpenGLES")
                else
                    add_links("GLESv2")
                end
            end
            add_cxxsnippets("gles_headers", [[
                #if __has_include(<GLES3/gl3.h>)
                #include <GLES3/gl3.h>
                #else
                #include <OpenGLES/ES3/gl.h>
                #endif
                static_assert(GL_MAJOR_VERSION != 0);
            ]])
        end
    option_end()
end

XOS_PICASSO_XPU = {
    metal = has_config("picasso_xpu_metal") and is_plat("macosx", "iphoneos", "appletvos", "applexros"),
    d3d12 = has_config("picasso_xpu_d3d12") and windows and has_config("picasso_xpu_has_d3d12"),
    vulkan = has_config("picasso_xpu_vulkan") and has_config("picasso_xpu_has_vulkan"),
    gles = has_config("picasso_xpu_gles") and has_config("picasso_xpu_has_gles"),
}
XOS_PICASSO_XPU.available = XOS_PICASSO_XPU.metal or XOS_PICASSO_XPU.d3d12 or
    XOS_PICASSO_XPU.vulkan or XOS_PICASSO_XPU.gles
