/**
 * @file msaa-fixture.mjs
 * @brief Shared WebGL test geometry and independent per-sample coverage model.
 */

export const msaaWidth = 112;
export const msaaHeight = 80;
export const msaaTriangles = [
    { points: [[7.25, 65.4], [56.65, 62.15], [32.35, 8.3]], z: 0, color: [1, 0, 0.25], opacity: 1 },
    { points: [[43.65, 67.65], [104.35, 53.2], [72.5, 12.3]], z: 0.25, color: [0, 1, 0.5], opacity: 0.5 },
];

/** @brief Standard four-sample positions in top-down pixels and their GL-oriented reflection. */
const standard = [[0.375, 0.125], [0.875, 0.375], [0.125, 0.625], [0.625, 0.875]];
const reflected = standard.map(([x, y]) => [x, 1 - y]);

/** @brief Unit-length outward normals allow a subpixel distance tolerance at each edge. */
const edges = msaaTriangles.map(({ points }) => points.map(([x, y], index) => {
    const [endX, endY] = points[(index + 1) % points.length];
    const length = Math.hypot(endX - x, endY - y);
    return { x, y, nx: (y - endY) / length, ny: (endX - x) / length };
}));

/** @brief Project the test triangles using the perspective camera at z=3 with a 45-degree FOV. */
const perspectiveEdges = msaaTriangles.map(({ points, z }) => {
    const halfHeight = (3 - z) * Math.tan(Math.PI / 8);
    const halfWidth = halfHeight * msaaWidth / msaaHeight;
    const screen = points.map(([x, y]) => [
        msaaWidth / 2 + (x - msaaWidth / 2) / halfWidth,
        msaaHeight / 2 + (y - msaaHeight / 2) / halfHeight,
    ]);
    return screen.map(([x, y], index) => {
        const [endX, endY] = screen[(index + 1) % screen.length];
        const length = Math.hypot(endX - x, endY - y);
        return { x, y, nx: (y - endY) / length, ny: (endX - x) / length };
    });
});

/**
 * @brief Exclude only the strip where subpixel raster rules can change SSAA coverage.
 * @param {number} offset Byte offset of the top-down RGB capture.
 * @param {number} perspectiveStart First sheet row with a perspective camera.
 * @return {boolean} Whether the pixel center is at least 0.75 pixel from both triangle edges.
 */
export function OutsideSsaaEdges(offset, perspectiveStart = 6) {
    const pixel = offset / 3;
    const row = Math.floor(pixel / msaaWidth);
    const x = pixel % msaaWidth + 0.5;
    const y = row % msaaHeight + 0.5;
    const projected = row < perspectiveStart * msaaHeight ? edges : perspectiveEdges;
    return projected.every(triangle => triangle.every(edge =>
        Math.abs((x - edge.x) * edge.nx + (y - edge.y) * edge.ny) >= 0.75));
}

/** @brief Resolve the premultiplied linear result for each combination of triangle coverage. */
const contributions = [
    [0, 0, 0], [255, 0, 63.75], [0, 127.5, 63.75], [127.5, 127.5, 95.625],
];

/**
 * @brief Compare each observed pixel with the analytically resolved RGB for one sample pattern.
 * @param {object} image Top-down two-slab RGB capture.
 * @param {number} row Row of the sheet to test, with the single-sample slab first.
 * @param {number[][]} pattern Sample positions relative to the upper left of a pixel.
 * @return {number} Maximum distance in RGB byte values from the allowed resolve.
 */
function PatternError(image, row, pattern) {
    let maximumError = 0;
    // Fixed-point edge setup can move a sample within 1/32 pixel of the geometric edge.
    // Permit either coverage only there. Colors and sample counts are still checked.
    const edgeRadius = 1 / 32;
    for (let y = 0; y < msaaHeight; ++y) {
        for (let x = 0; x < msaaWidth; ++x) {
            let totals = [[0, 0, 0]];
            for (const [sx, sy] of pattern) {
                const coverage = edges.map(triangle => {
                    const distance = Math.max(...triangle.map(({ x: ex, y: ey, nx, ny }) =>
                        nx * (x + sx - ex) + ny * (y + sy - ey)));
                    if (Math.abs(distance) <= edgeRadius) return [0, 1];
                    return [Number(distance < 0)];
                });
                totals = totals.flatMap(rgb => coverage[0].flatMap(opaque => coverage[1].map(alpha =>
                    contributions[opaque + 2 * alpha].map((c, i) => rgb[i] + c))));
            }
            const offset = ((row * msaaHeight + y) * msaaWidth + x) * 3;
            const pixelError = Math.min(...totals.map(rgb => Math.max(...rgb.map((c, i) =>
                Math.abs(image.pixels[offset + i] - Math.round(c / pattern.length))))));
            maximumError = Math.max(maximumError, pixelError);
        }
    }
    return maximumError;
}

/**
 * @brief Check every pixel against one consistent sample pattern for each slab.
 * @param {object} image Top-down RGB capture returned by the browser or parsed from PPM.
 * @return {{single: number, resolved: number, pattern: string}} Error and selected sample orientation.
 */
export function CompareMsaaRaster(image) {
    if (image.width !== msaaWidth || image.height !== 2 * msaaHeight) {
        throw new Error("Unexpected dimensions for the MSAA coverage fixture");
    }
    const single = PatternError(image, 0, [[0.5, 0.5]]);
    const topDown = PatternError(image, 1, standard);
    const bottomUp = PatternError(image, 1, reflected);
    return {
        single,
        resolved: Math.min(topDown, bottomUp),
        pattern: topDown <= bottomUp ? "top-down" : "bottom-up",
    };
}
