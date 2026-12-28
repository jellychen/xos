target("sr3d_sculpt_ui_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("ui", "sr3d-model", "sr3d-threading", "nerion", "subscriber", "val")
    add_includedirs("../..")
    local root = "../../app/sr3d/"
    add_files("sculpt-ui-tests.cc", root .. "components/act/aio/m.cc",
              root .. "components/res/assets.cc", root .. "event/action.cc", root .. "event/window.cc")
    for _, name in ipairs({
        "action-layer", "brush-adjust", "brush-button", "brush-rail", "brush-settings", "brush-value",
        "button", "candidate-review", "icon", "inspector-reveal", "label", "layout", "mirror-axes",
        "property-cell", "recent-brushes", "scroll-pane", "sculpt-header", "sculpt-levels",
        "sculpt-mask", "sculpt-matcap", "sculpt-paint", "sculpt-properties", "sculpt-shortcuts",
        "sculpt-slots", "section", "section-header", "status-bar", "toggle-cell", "transform-field", "voxel-settings"
    }) do
        add_files(root .. "components/module/" .. name .. "/v.cc")
    end
    add_defines('SR3D_TEST_ASSETS="' .. path.absolute(root .. "assets", os.scriptdir()) .. '"')
    add_tests("sculpt-ui", {timeout = 180})
target_end()

target("sr3d_scene_tree_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("ui", "sr3d-model", "sr3d-threading", "nerion", "subscriber", "val")
    add_includedirs("../..")
    local root = "../../app/sr3d/"
    add_files("scene-tree-tests.cc", root .. "components/module/scene-tree/*.cc",
              root .. "components/res/assets.cc", root .. "event/action.cc", root .. "event/window.cc")
    for _, name in ipairs({"action-layer", "button", "icon", "label", "layout", "material-kind",
                           "material-label", "scene-branch", "scene-cell", "scene-disclosure",
                           "scene-header", "section", "section-header", "workspace-divider"}) do
        add_files(root .. "components/module/" .. name .. "/v.cc")
    end
    add_defines('SR3D_TEST_ASSETS="' .. path.absolute(root .. "assets", os.scriptdir()) .. '"')
    add_tests("scene-tree", {timeout = 30})
target_end()

target("sr3d_selection_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("nerion", "sr3d-threading")
    add_includedirs("../..")
    add_files("selection-tests.cc", "../../app/sr3d/components/module/dashboard/object-picker.cc")
    add_tests("selection", {timeout = 90})
target_end()

target("sr3d_light_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("nerion", "sr3d-threading")
    add_includedirs("../..")
    add_files("light-tests.cc", "../../app/sr3d/components/module/dashboard/light-motion.cc")
    add_tests("lights", {timeout = 90})
target_end()

target("sr3d_orbit_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    add_deps("sr3d-threading", "subscriber", "val")
    local glm_root = get_config("glm_root")
    if glm_root and glm_root ~= "" then
        add_includedirs(path.join(glm_root, "include"))
    else
        add_packages("glm")
    end
    add_includedirs("../..")
    add_files("orbit-tests.cc", "../../app/sr3d/model/scene-outline.cc", "../../app/sr3d/components/act/aio/m.cc",
              "../../app/sr3d/components/module/dashboard/spherical-camera.cc",
              "../../app/sr3d/event/*.cc")
    add_tests("orbit", {timeout = 30})
target_end()

target("sr3d_overlay_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("nerion", "sr3d-threading")
    add_includedirs("../..")
    add_files("overlay-tests.cc")
    add_tests("overlay", {timeout = 60})
target_end()

target("sr3d_remesh_tests")
    set_kind("binary")
    set_default(false)
    set_rundir(os.projectdir())
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("sr3d-model", "nerion")
    add_includedirs("../..", "../../components/turbo-shape")
    add_files("remesh-tests.cc")
    add_tests("remesh", {timeout = 60})
target_end()

target("sr3d_topology_tests")
    set_kind("binary")
    set_default(false)
    set_rundir(os.projectdir())
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("sr3d-model","nerion")
    add_includedirs("../..")
    add_includedirs("../../components/turbo-shape")
    add_files("topology-tests.cc", "mirror-tests.cc", "surface-tests.cc", "channel-tests.cc", "pick-tests.cc",
              "../../app/sr3d/components/act/aio/stroke-queue.cc")
    add_tests("topology",{timeout = 60})
target_end()

target("sr3d_brush_audit")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("sr3d-model", "nerion")
    add_includedirs("../..", "../../components/turbo-shape")
    add_files("brush-audit.cc")
target_end()

target("sr3d_dense_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("sr3d-model", "nerion")
    add_includedirs("../..")
    add_files("dense-tests.cc")
    add_tests("dense", {timeout=60})
    add_tests("dense-quads", {runargs = {"320", "quad"}, timeout = 60})
    add_tests("dense-stroke", {runargs = {"320", "tri", "stroke"}, timeout = 60})
    add_tests("dense-tiles", {runargs = {"320", "tri", "tiles"}, timeout = 60})
target_end()

target("sr3d_font_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("ui", "system-fonts", "sr3d-threading", "nerion")
    add_includedirs("../..")
    local font = "../../app/sr3d/components/act/font/"
    add_files("font-tests.cc", font .. "m.cc", font .. "row.cc", font .. "sample.cc", font .. "portable.cc")
    if is_plat("macosx") then
        add_files(font .. "typeface.mm", {mxxflags = "-fobjc-arc"})
    elseif is_plat("windows") then
        add_cxxflags("/utf-8", {tools = "cl"})
    end
    add_tests("fonts", {timeout = 30})
target_end()

-- The UI-only configuration omits benchmark/xmake.lua. Exercise the same integrator here.
if has_config("ui_only") and (not NXR_FEATURES or NXR_FEATURES.path_tracing) then
    target("sr3d_tracer_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("nerion","sr3d-threading")
        add_includedirs("../..")
        add_files("../tracer/tracer-tests.cc")
        if is_plat("macosx") and (get_config("nerion_backends") or "auto"):find("metal") then
            add_defines("NXR_TEST_METAL_TRACER")
        end
        add_tests("trace", {timeout = 180})
    target_end()
end

if not NXR_FEATURES or NXR_FEATURES.path_tracing then
    target("sr3d_trace_cache_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("nerion", "sr3d-threading")
        add_includedirs("../..")
        add_files("trace-cache-tests.cc")
    target_end()
    target("sr3d_trace_performance")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("nerion","sr3d-threading")
        add_includedirs("../..")
        add_files("trace-performance.cc", "../../app/sr3d/components/module/dashboard/finish-material.cc")
    target_end()
    target("sr3d_render_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("nerion","sr3d-threading")
        add_includedirs("../..")
        add_files("render-tests.cc", "../../app/sr3d/components/module/dashboard/finish-material.cc")
    target_end()
end

target("sr3d_rig_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("sr3d-model", "nerion")
    add_includedirs("../..")
    add_files("rig-tests.cc")
    add_tests("rig", {timeout = 90})
target_end()

target("sr3d_text_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("sr3d-model", "nerion", "system-fonts")
    add_includedirs("../..")
    add_files("text-tests.cc")
    add_tests("text", {timeout = 30})
target_end()

target("sr3d_timeline_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("ui", "sr3d-model", "sr3d-threading", "nerion", "subscriber", "val")
    add_includedirs("../..")
    local root = "../../app/sr3d/"
    add_files("timeline-tests.cc", root .. "components/module/timeline/*.cc",
              root .. "components/module/physics-settings/drop-chart.cc",
              root .. "components/res/assets.cc", root .. "event/window.cc",
              root .. "components/act/aio/m.cc")
    for _, name in ipairs({"button", "transform-field", "layout", "label", "physics-settings", "inspector-reveal", "toggle-cell", "icon", "section", "section-header", "action-layer"}) do
        add_files(root .. "components/module/" .. name .. "/v.cc")
    end
    add_defines('SR3D_TEST_ASSETS="' .. path.absolute(root .. "assets", os.scriptdir()) .. '"')
    if not XOS_UI_ENABLED_VIEWS.check_box then
        add_files("../../components/ui/view/controller/basic/check-box.cc")
    end
    if not XOS_UI_ENABLED_VIEWS.switch then
        add_files("../../components/ui/view/controller/basic/switch.cc")
    end
    add_tests("timeline", {timeout = 30})
target_end()

target("sr3d_menu_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("ui", "sr3d-model", "sr3d-threading", "nerion", "subscriber", "val")
    add_includedirs("../..")
    local root = "../../app/sr3d/"
    add_files("menu-tests.cc", root .. "components/act/aio/m.cc", root .. "components/res/assets.cc",
              root .. "event/action.cc", root .. "event/window.cc")
    add_files(root .. "components/module/navigation/v.cc", root .. "event/camera.cc",
              root .. "components/module/dashboard/c.cc", root .. "components/module/dashboard/menu/v.cc",
              root .. "components/module/dashboard/spherical-camera.cc")
    for _, name in ipairs({
        "action-layer", "add-menu", "application-menu", "button", "document-menu", "edit-header", "edit-picking", "icon",
        "import-menu", "label", "language-menu", "layout", "light-menu", "light-picker",
        "material-kind", "material-label", "material-menu", "menu-item", "menu-layer",
        "mode-label", "mode-menu", "object-header", "placement-menu", "render-header",
        "scene-filter-menu", "scroll-pane", "theme-menu", "title-bar", "transform-field",
        "surface", "section", "section-header", "property-cell", "toggle-cell", "camera-settings", "sculpt-matcap"
    }) do
        add_files(root .. "components/module/" .. name .. "/v.cc")
    end
    if not XOS_UI_ENABLED_VIEWS.color_picker then
        add_files("../../components/ui/view/x/color-picker-surface.cc")
    end
    add_defines('SR3D_TEST_ASSETS="' .. path.absolute(root .. "assets", os.scriptdir()) .. '"')
    add_tests("menus", {timeout = 30})
target_end()

target("sr3d_shading_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_includedirs("../..", "../../components/turbo-shape")
    add_deps("sr3d-model", "nerion", "sr3d-threading", "subscriber", "val")
    local dashboard = "../../app/sr3d/components/module/dashboard/"
    add_files("shading-tests.cc", dashboard .. "shaded-surface.cc", dashboard .. "shading-queue.cc",
              "../../app/sr3d/components/act/aio/m.cc", "../../app/sr3d/event/*.cc")
    add_tests("shading", {timeout = 60})
target_end()

target("sr3d_ai_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("sr3d-ai", "sr3d-threading", "ui", "net", "common", "subscriber", "val")
    add_includedirs("../..")
    local root = "../../app/sr3d/"
    add_files("assistant-tests.cc", root .. "event/action.cc", root .. "event/window.cc",
              root .. "components/module/assistant/m.cc")
    add_defines('SR3D_TEST_ASSETS="' .. path.absolute(root .. "assets", os.scriptdir()) .. '"')
    add_tests("assistant", {timeout = 30})
target_end()

target("sr3d_cad_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("sr3d-model", "nerion")
    add_includedirs("../..", "../../components/turbo-shape")
    add_files("cad-tests.cc", "../../app/sr3d/components/act/aio/m.cc")
    add_tests("cad", {timeout = 60})
target_end()
