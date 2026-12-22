/**
 * @file three-example-scope.mjs
 * @brief Project scope for official Three.js parity.
 */

/**
 * r187 pages that explicitly draw Canvas2D content or use CanvasTexture or
 * OffscreenCanvas. A WebGL or WebGPU presentation canvas alone is in scope.
 */
const canvasExamples = new Set([
    "css3d_molecules",
    "misc_exporter_gltf",
    "misc_uv_tests",
    "webgl_geometry_colors",
    "webgl_geometry_colors_lookuptable",
    "webgl_geometry_terrain",
    "webgl_geometry_terrain_raycast",
    "webgl_lights_rectarealight",
    "webgl_loader_imagebitmap",
    "webgl_loader_texture_lottie",
    "webgl_loader_vox",
    "webgl_materials_blending",
    "webgl_materials_blending_custom",
    "webgl_materials_physical_clearcoat",
    "webgl_materials_physical_transmission",
    "webgl_materials_texture_canvas",
    "webgl_materials_texture_filters",
    "webgl_materials_texture_manualmipmap",
    "webgl_multiple_elements_text",
    "webgl_multiple_views",
    "webgl_panorama_cube",
    "webgl_raycaster_texture",
    "webgl_shadowmap_pointlight",
    "webgl_test_memory",
    "webgl_texture3d_partialupdate",
    "webgl_tsl_clearcoat",
    "webgl_volume_cloud",
    "webgl_worker_offscreencanvas",
    "webgpu_centroid_sampling",
    "webgpu_clearcoat",
    "webgpu_color_grading",
    "webgpu_compute_texture_3d",
    "webgpu_materials_texture_manualmipmap",
    "webgpu_materials_transmission",
    "webgpu_multiple_canvas",
    "webgpu_postprocessing_ao",
    "webgpu_shadowmap_pointlight",
    "webgpu_test_memory",
    "webgpu_tsl_vfx_flames",
    "webgpu_unwrap",
    "webgpu_volume_cloud",
]);

/**
 * @brief Skip XR, video, camera and Canvas examples before opening a page.
 * @param {{id: string, group: string}} entry Example in the pinned manifest.
 * @return {string | null} Known exclusion before loading the page.
 */
export function KnownExclusion(entry) {
    if (entry.group === "webxr" || /^(?:webgl|webgpu)_xr_/.test(entry.id)) return "xr";
    if (/(?:^|_)(?:video|webcam|youtube)(?:_|$)/.test(entry.id) ||
        entry.id === "webgpu_lights_projector") return "video";
    if (canvasExamples.has(entry.id)) return "canvas2d";
    return null;
}

/**
 * @brief Classify a settled page whose only rendering output is video or Canvas2D.
 * @param {object} evidence Recorded contexts and visible page output.
 * @return {string | null} Evidence-backed exclusion, retaining pages with any 3D path.
 */
export function ObservedExclusion(evidence) {
    if (/^(?:WebXR|VR|AR)\b/i.test(evidence.platformMessage || "")) return "xr";
    if (evidence.platformMessage || evidence.webgl || evidence.webgpu || evidence.gpuCanvases ||
        evidence.workers || evidence.vector > 1 || evidence.transformed > 2) {
        return null;
    }
    if (evidence.visibleVideos > 0) return "video";
    if (evidence.paintedCanvases2d > 0) return "canvas2d";
    return null;
}
