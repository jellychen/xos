/**
 * @file three-example-scope.mjs
 * @brief Project scope for official Three.js parity.
 */

/**
 * @brief Exclude examples documented to need an XR session or to display video embeds.
 * @param {{id: string, group: string}} entry Example in the pinned manifest.
 * @return {string | null} Known exclusion before loading the page.
 */
export function KnownExclusion(entry) {
    if (entry.group === "webxr" || /^(?:webgl|webgpu)_xr_/.test(entry.id)) return "xr";
    // This CSS3D example positions YouTube embeds without rendering its own scene.
    if (entry.id === "css3d_youtube") return "video";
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
