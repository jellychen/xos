option("printer_slicer_glm_include")
    set_showmenu(true)
    set_description("Use an installed GLM include directory for printer-slicer")
option_end()

local glm_include = get_config("printer_slicer_glm_include")
if not glm_include then
    add_requires("glm 1.0.3", {configs = {header_only = true}})
end

target("printer-slicer")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_headerfiles("(printer-slicer.h|pipeline.h|mesh-view.h|slice-options.h|slice-error.h|layer.h|toolpath.h|contour.h|gcode.h|motion-profile.h|triangle.h|support-mode.h|support-contact.h|support-material.h|tree-support-mechanics.h|preview-mesh.h|preview-options.h|preview-layer-range.h)",
                    {prefixdir = "components/printer-slicer"})
    add_files("printer-slicer.cc", "mesh/*.cc", "passes/layer-plan/*.cc", "passes/contours/*.cc", "geometry/*.cc",
              "passes/walls/*.cc", "passes/infill/*.cc", "passes/supports/*.cc", "formats/*.cc", "preview/*.cc")
    if glm_include then
        add_sysincludedirs(glm_include, {public = true})
    else
        add_packages("glm", {public = true})
    end
    if is_plat("linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "mingw") then
        add_syslinks("pthread")
    end
target_end()
