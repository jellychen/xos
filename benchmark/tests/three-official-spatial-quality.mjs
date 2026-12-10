/**
 * @file three-official-spatial-quality.mjs
 * @brief Measure each official pose against a supersampled rendering of the same page.
 */

/**
 * @brief Compare the displayed image to a box-filtered 2× reference in linear light.
 * @param {object} high RGB8 sRGB reference sheet with twice the width and height.
 * @param {object} sample Normal-resolution stock or native sheet in the same pose order.
 * @param {number[]} frames One-based animation ticks in the sheets.
 * @return {number[]} Per-pose RMS linear-channel error in the range [0, 1].
 */
export function SpatialErrors(high, sample, frames) {
    const { width, height, pixels } = sample;
    if (!frames.length || !width || !height || height % frames.length !== 0 ||
        high.width !== width * 2 || high.height !== height * 2 ||
        pixels.length !== width * height * 3 || high.pixels.length !== pixels.length * 4) {
        throw new Error("The spatial reference and the normal-resolution poses must align");
    }
    const linear = Float64Array.from({ length: 256 }, (_, value) => {
        const srgb = value / 255;
        return srgb <= 0.04045 ? srgb / 12.92 : ((srgb + 0.055) / 1.055) ** 2.4;
    });
    const stride = high.width * 3;
    const poseHeight = height / frames.length;
    return frames.map((_, pose) => {
        let squaredError = 0;
        for (let y = pose * poseHeight; y < (pose + 1) * poseHeight; ++y) {
            for (let x = 0; x < width; ++x) {
                const origin = (y * high.width + x) * 6;
                const dest = (y * width + x) * 3;
                // Filter each 2×2 footprint independently, including the edge of every pose.
                for (let c = 0; c < 3; ++c) {
                    const i = origin + c;
                    const average = (linear[high.pixels[i]] + linear[high.pixels[i + 3]] +
                        linear[high.pixels[i + stride]] + linear[high.pixels[i + stride + 3]]) / 4;
                    squaredError += (linear[pixels[dest + c]] - average) ** 2;
                }
            }
        }
        return Math.sqrt(squaredError / (poseHeight * width * 3));
    });
}
