if XOS_UI_ENABLED_VIEWS.nerion_view and XOS_UI_ENABLED_VIEWS.button and XOS_UI_ENABLED_VIEWS.label and
    XOS_UI_ENABLED_VIEWS.image and XOS_UI_ENABLED_VIEWS.svg and
    XOS_UI_ENABLED_VIEWS.text_field and XOS_UI_ENABLED_VIEWS.file_picker and
    XOS_UI_ENABLED_VIEWS.scroll_view and XOS_UI_ENABLED_VIEWS.list_view and XOS_UI_ENABLED_VIEWS.slider and
    XOS_COMPONENTS.font and get_config("font") ~= false and
    XOS_COMPONENTS["system-fonts"] and get_config("system-fonts") ~= false and
    XOS_COMPONENTS["file-selector"] and get_config("file-selector") ~= false and
    XOS_COMPONENTS.subscriber and XOS_COMPONENTS.val and
    XOS_COMPONENTS.net and get_config("net") ~= false and
    get_config("subscriber") ~= false and get_config("val") ~= false then
    if has_config("ui_only") then
        if not has_config("ui_video") then
            includes("../../components/net/xmake.lua")
        end
        includes("../../components/font/xmake.lua")
        includes("../../components/system-fonts/xmake.lua")
        includes("../../components/file-selector/xmake.lua")
        includes("../../components/subscriber/xmake.lua")
        if not has_config("ui_scripter") then
            includes("../../components/val/xmake.lua")
        end
    end
    -- UI-only builds do not register the full modeling library. Compile its
    -- mesh and exact geometry kernels without the Python stack.
    local importer = "turbo-shape"
    if has_config("ui_only") or not XOS_COMPONENTS["turbo-shape"] or
       not has_config("turbo_shape_solid") or not has_config("turbo_shape_surface") or not has_config("turbo_shape_soup") or not has_config("turbo_shape_rig") or
       not has_config("turbo_shape_sculpter") or not has_config("turbo_shape_voxels") or
       not has_config("turbo_shape_occlusion") or not has_config("turbo_shape_bvh") or not has_config("turbo_shape_convert") or get_config("turbo-shape") == false then
        add_requires("eigen 3.4.0")
        importer = "sr3d-mesh-io"
        target(importer)
            set_kind("static")
            set_default(false)
            set_languages("cxx20")
            set_exceptions("cxx")
            add_deps("nerion", "common")
            add_packages("eigen", {public = true})
            add_defines("GLM_ENABLE_EXPERIMENTAL", "TS_SERIAL=1", "TS_HAS_VOXELS", "TS_HAS_CONVERT", "TS_HAS_BVH", {public = true})
            if is_plat("windows") then
                -- The surface headers use the math constants exposed by the Windows CRT.
                add_defines("_USE_MATH_DEFINES", {public = true})
            end
            local ts = "../../components/turbo-shape/"
            add_includedirs(ts)
            -- Share the editor scheduler for sculpt batches. Other standalone operators stay serial.
            add_files(ts .. "sculpter/**.cc", {defines = "TS_SCULPT_USE_COMMON=1", includedirs = "../.."})
            if XOS_NERION_CAD_KERNEL then
                add_deps(XOS_NERION_CAD_KERNEL)
            else
                add_files(ts .. "solid/**.cc", ts .. "base/io/mesh/*.cc")
            end
            add_files(ts .. "base/parameters-scoped.cc",
                      ts .. "base/containers/raw-buffer.cc", ts .. "base/math/mesh-3d.cc", ts .. "base/math/vertex-stencil.cc",
                      ts .. "soup/doctor/*.cc", ts .. "soup/manifold.cc", ts .. "soup/soup.cc", ts .. "soup/io/*.cc", ts .. "soup/tess/*.cc",
                      ts .. "tessellation/*.cc", ts .. "base/math/angle.cc",
                      ts .. "soup/soup-creator.cc")
            -- Include the solid quadrangulation solver and its validators in the UI build.
            add_files(ts .. "tris/quad*.cc", ts .. "tris/tris.cc", ts .. "tris/manifold.cc",
                      ts .. "tris/tris-builder.cc", ts .. "tris/tris-from-soup.cc",
                      ts .. "tris/tris-to-soup.cc", ts .. "soup/packed-contact.cc",
                      ts .. "base/graph/maximum-flow.cc", ts .. "bvh/bvh.cc",
                      ts .. "base/math/spatial/aabb/box.cc", ts .. "base/math/spatial/aabb/tree*.cc")
            -- Retain the native halfedge operators in standalone UI builds.
            add_files(ts .. "base/containers/sparse-mask.cc", ts .. "base/mem/status.cc",
                      ts .. "base/math/spatial/accumulate-normal.cc", ts .. "base/math/spatial/plane.cc",
                      ts .. "surface/*.cc", ts .. "surface/algorithms/*.cc",
                      ts .. "base/parallel/parallel.cc", ts .. "base/math/spatial/aabb/box-tree.cc",
                      ts .. "rig/**.cc", ts .. "voxels/*.cc", ts .. "bvh/triangle-projector.cc",
                      ts .. "occlusion/*.cc",
                      ts .. "convert/surface-mesh-to-voxel.cc", ts .. "convert/voxels-to-surface-mesh.cc",
                      ts .. "surface/doctor/*.cc", ts .. "surface/manifold/*.cc",
                      ts .. "surface/operator/**.cc", ts .. "base/math/line*.cc",
                      ts .. "base/math/collinear.cc", ts .. "base/math/mesh-2d.cc",
                      ts .. "convert/soup-to-mesh.cc", ts .. "convert/surface-mesh-to-soup.cc")
            remove_files(ts .. "surface/operator/deformation/op-convex-hull.cc",
                         ts .. "surface/operator/uv/**.cc", ts .. "surface/operator/parameterization/**.cc")
            for _, name in ipairs({"cube", "cylinder", "sphere", "cone", "torus", "pyramid"}) do
                add_files(ts .. "soup/embedded/shape/" .. name .. ".cc")
            end
        target_end()
    end
    -- Keep the package runtime discoverable by the editor and the standalone tests.
    local threaded = has_config("common_onetbb") or has_config("ui_onetbb")
    local tbb_root = get_config("tbb_root") or ""
    target("sr3d-threading")
        set_kind("headeronly")
        set_default(false)
        add_deps("common", {public = true})
        if threaded and tbb_root == "" and not is_plat("windows") then
            add_packages("tbb")
            on_load(function (target)
                local package = target:pkg("tbb")
                if package then
                    target:add("rpathdirs", path.join(package:installdir(), "lib"), {public = true})
                end
            end)
        end
    target_end()
    target("sr3d-model")
        set_kind("static")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_includedirs("../..", "../../components/turbo-shape")
        add_files("model/*.cc", "model/surface/*.cc")
        add_deps("nerion", "sr3d-threading", importer, "font", "system-fonts")
        if importer == "sr3d-mesh-io" then
            add_defines("GLM_ENABLE_EXPERIMENTAL", "TS_SERIAL=1")
        end
    target_end()
    target("sr3d-ai")
        set_kind("static")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_includedirs("../..")
        add_deps("net", "common", "subscriber", "ui")
        add_files("ai/*.cc")
    target_end()
    target("sr3d")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_targetdir("$(builddir)/$(plat)/$(arch)/$(mode)/sr3d")
        add_includedirs("../..")
        add_deps("ui", "common", "file-selector", "nerion", "subscriber", "val", "sr3d-model", "system-fonts", "sr3d-ai")
        add_files("app.cc", "components/**.cc", "event/**.cc", "platform/options.cc", "platform/theme.cc")
        -- Use the same selectable Markdown controls in the desktop and reduced UI profiles.
        local ext = "../../components/ui/view/controller/ext/"
        if not XOS_UI_ENABLED_VIEWS.markdown_view then
            add_files(ext .. "markdown-view.cc", ext .. "markdown-parser.cc", ext .. "markdown-syntax.cc",
                ext .. "markdown-inline.cc", ext .. "markdown-entities.cc")
        end
        if not XOS_UI_ENABLED_VIEWS.rich_text then
            add_files(ext .. "rich-text.cc", ext .. "rich-text-layout.cc")
            if not XOS_UI_ENABLED_VIEWS.rich_editor then
                add_files(ext .. "rich-delta.cc", ext .. "rich-line-style.cc", ext .. "rich-document.cc")
            end
        end
        if not XOS_UI_ENABLED_VIEWS.check_box then
            add_files("../../components/ui/view/controller/basic/check-box.cc")
        end
        if not XOS_UI_ENABLED_VIEWS.switch then
            add_files("../../components/ui/view/controller/basic/switch.cc")
        end
        -- Minimal UI builds omit the standalone picker window. Reuse its native HSV surfaces.
        if not XOS_UI_ENABLED_VIEWS.color_picker then
            add_files("../../components/ui/view/x/color-picker-surface.cc")
        end
        if is_plat("windows") then
            add_files("platform/windows.cc")
            add_syslinks("comdlg32")
            add_ldflags("/SUBSYSTEM:WINDOWS", {tools = "link", force = true})
            add_ldflags("-mwindows", {tools = {"gxx", "clangxx"}, force = true})
            add_cxxflags("/utf-8", {tools = "cl"})
        elseif is_plat("linux") then
            add_files("platform/linux.cc")
        elseif is_plat("macosx") then
            add_frameworks("UniformTypeIdentifiers")
            add_ldflags("-Wl,-headerpad_max_install_names", {force = true})
            add_files("platform/macos.mm", "components/act/font/typeface.mm", {mxxflags = "-fobjc-arc"})
        end
        if threaded and is_plat("macosx") then
            add_rpathdirs("@executable_path/../Frameworks")
            if tbb_root == "" then
                add_packages("tbb")
            end
        end
        after_build(function (target)
            os.cp(path.join(target:scriptdir(), "assets"), target:targetdir())
            local sdk = get_config("oidn_root")
            if sdk and sdk ~= "" and target:is_plat("windows") then
                os.cp(path.join(sdk, "bin", "*.dll"), target:targetdir())
                os.cp(path.join(sdk, "doc", "*.txt"), path.join(target:targetdir(), "oidn-notices") .. "/")
            end
            if target:is_plat("macosx") then
                local root = target:scriptdir()
                os.vrunv("/usr/bin/python3", {path.join(root, "platform/macos/bundle.py"),
                    target:targetfile(), path.join(root, "assets")})
            end
        end)
    target_end()
    includes("../../benchmark/sr3d/xmake.lua")
end
