/**
 * @file three-wide-lines-bench.mjs
 * @brief Timed stock Three.js counterpart to the native million-segment fixture.
 */

import * as THREE from "three";
import { LineMaterial } from "three/addons/lines/LineMaterial.js";
import { LineSegments2 } from "three/addons/lines/LineSegments2.js";
import { LineSegmentsGeometry } from "three/addons/lines/LineSegmentsGeometry.js";

/**
 * @brief Read elapsed GPU queries after the driver makes all samples available.
 * @param {WebGL2RenderingContext} gl Context that submitted the queries.
 * @param {EXT_disjoint_timer_query_webgl2} timer Elapsed timer extension.
 * @param {WebGLQuery[]} queries One query per warmed frame.
 * @return {Promise<number[]>} Valid GPU durations in milliseconds.
 */
async function ResolveGpuQueries(gl, timer, queries) {
    const deadline = performance.now() + 5000;
    while (queries.some(query => !gl.getQueryParameter(query, gl.QUERY_RESULT_AVAILABLE))) {
        if (performance.now() >= deadline) throw new Error("Timed out collecting GPU elapsed queries");
        await new Promise(resolve => setTimeout(resolve, 0));
    }
    if (gl.getParameter(timer.GPU_DISJOINT_EXT) || gl.getError() !== gl.NO_ERROR) {
        throw new Error("WebGL2 GPU elapsed samples were invalidated");
    }
    const elapsed = queries.map(query => gl.getQueryParameter(query, gl.QUERY_RESULT) / 1e6);
    if (!elapsed.every(time => Number.isFinite(time) && time > 0)) {
        throw new Error("WebGL2 returned an invalid GPU elapsed time");
    }
    return elapsed;
}

/**
 * @brief Collect GPU elapsed queries for draw submissions to the canvas.
 * @param {WebGL2RenderingContext} gl Active context used for the measured render calls.
 * @param {() => void} frame Draw one frame into the canvas framebuffer.
 * @param {number} samples Number of frames to time after warm-up.
 * @return {Promise<number[]>} GPU durations in milliseconds.
 */
async function TimeCanvasFrames(gl, frame, samples) {
    const timer = gl.getExtension("EXT_disjoint_timer_query_webgl2");
    if (!timer) throw new Error("This WebGL2 context has no GPU elapsed query support");
    const animationFrame = () => new Promise(resolve => requestAnimationFrame(resolve));
    // Run each sample in an ordinary canvas animation frame and resolve its query asynchronously.
    const queries = [];
    try {
        for (let i = 0; i < 6; ++i) {
            await animationFrame();
            frame();
        }
        for (let i = 0; i < samples; ++i) {
            await animationFrame();
            const query = gl.createQuery();
            if (!query) throw new Error("Could not allocate the WebGL2 GPU elapsed query");
            queries.push(query);
            gl.beginQuery(timer.TIME_ELAPSED_EXT, query);
            frame();
            gl.endQuery(timer.TIME_ELAPSED_EXT);
            gl.flush();
        }
        return await ResolveGpuQueries(gl, timer, queries);
    } finally {
        for (const query of queries) gl.deleteQuery(query);
    }
}

/**
 * @brief Measure CPU submission and offscreen GPU rendering independently of readback.
 * @param {WebGL2RenderingContext} gl Context for the offscreen target.
 * @param {() => void} render Submit one frame.
 * @param {() => void} read Drain one frame outside the timing interval.
 * @param {number} samples Number of warmed frames per phase.
 * @return {Promise<{cpuSubmit: number, gpuRender: ?number}>} Median durations in milliseconds.
 */
export async function ProfileOffscreenFrames(gl, render, read, samples) {
    const cpu = [];
    for (let i = 0; i < samples; ++i) {
        const start = performance.now();
        render();
        cpu.push(performance.now() - start);
        read();
    }
    cpu.sort((a, b) => a - b);
    const cpuSubmit = cpu[Math.floor(samples / 2)];
    const timer = gl.getExtension("EXT_disjoint_timer_query_webgl2");
    if (!timer) return { cpuSubmit, gpuRender: null };
    const queries = [];
    try {
        for (let i = 0; i < samples; ++i) {
            const query = gl.createQuery();
            if (!query) throw new Error("Could not allocate the WebGL2 GPU elapsed query");
            queries.push(query);
            gl.beginQuery(timer.TIME_ELAPSED_EXT, query);
            render();
            gl.endQuery(timer.TIME_ELAPSED_EXT);
            // Keep the synchronous pixel transfer outside the GPU query.
            read();
        }
        const elapsed = await ResolveGpuQueries(gl, timer, queries);
        elapsed.sort((a, b) => a - b);
        return { cpuSubmit, gpuRender: elapsed[Math.floor(samples / 2)] };
    } finally {
        for (const query of queries) gl.deleteQuery(query);
    }
}

/**
 * @brief Package the final framebuffer for RGB image comparison in the runner.
 * @param {Uint8Array} rgba RGBA target pixels in WebGL's bottom-up order.
 * @param {number} width Framebuffer width.
 * @param {number} height Framebuffer height.
 * @return {string} Base64 top-down RGB pixels.
 */
function EncodeRgb(rgba, width, height) {
    const rgb = new Uint8Array(width * height * 3);
    for (let y = 0; y < height; ++y) {
        const source = (height - 1 - y) * width * 4;
        for (let x = 0; x < width; ++x) {
            const pixel = source + x * 4;
            const target = (y * width + x) * 3;
            rgb[target] = rgba[pixel];
            rgb[target + 1] = rgba[pixel + 1];
            rgb[target + 2] = rgba[pixel + 2];
        }
    }
    const chunks = [];
    for (let i = 0; i < rgb.length; i += 16384) {
        chunks.push(String.fromCharCode(...rgb.subarray(i, i + 16384)));
    }
    return btoa(chunks.join(""));
}

/**
 * @brief Time stock Three.js with the same authored wide-line workload as the native renderer.
 * @param {{spread?: boolean, gpu?: boolean, dashed?: boolean, worldBands?: number, capture?: boolean}}
 * options Workload placement, timing, line units and optional RGB capture.
 * @return {Promise<object>} Dimensions, sample timings and optional pixels.
 */
export async function BenchmarkWideLines({
    spread = false, gpu = false, dashed = false, worldBands = 0, capture = false,
} = {}) {
    const width = 768, height = 512, count = 1_000_000, samples = 13;
    const positions = new Float32Array(6 * count);
    // Match the endpoints in BenchmarkWideLines() before starting the timer.
    for (let i = 0; i < count; ++i) {
        const band = spread || worldBands ? Math.floor(i / 8192) % (worldBands || 16) : 0;
        const x = band * width + (i * 73 + Math.floor(i / 488)) % 738 + 0.25;
        const y = (i * 53 + Math.floor(i / 738)) % 488 + 0.25;
        const z = -(i % 7) * 0.03125;
        const offset = 6 * i;
        positions[offset]     = x;
        positions[offset + 1] = y;
        positions[offset + 2] = z;
        positions[offset + 3] = x + 2.25;
        positions[offset + 4] = y + (i % 2 ? 1.75 : -1.75);
        positions[offset + 5] = z;
    }
    const geometry = new LineSegmentsGeometry().setPositions(positions);
    const material = new LineMaterial({ color: new THREE.Color(0.6, 0.8, 0.4), linewidth: 1.75,
        worldUnits: worldBands !== 0, dashed, dashSize: 1.25, gapSize: 0.875,
        alphaToCoverage: true, transparent: true,
        premultipliedAlpha: true, depthWrite: false });
    const scene = new THREE.Scene();
    const lines = new LineSegments2(geometry, material);
    if (dashed) lines.computeLineDistances();
    scene.add(lines);
    const camera = new THREE.OrthographicCamera(0, width, height, 0, 0.1, 20);
    camera.position.z = 4;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = gpu ? null : new THREE.WebGLRenderTarget(width, height);
    const render = () => renderer.render(scene, camera);
    try {
        renderer.setSize(width, height, false);
        renderer.setRenderTarget(target);
        let elapsed, profile, base64;
        if (gpu) {
            document.body.appendChild(renderer.domElement);
            elapsed = await TimeCanvasFrames(renderer.getContext(), render, samples);
            if (renderer.info.render.calls !== 1) throw new Error("The canvas fixture did not submit one line draw");
        } else {
            const pixels = new Uint8Array(width * height * 4);
            const read = () => renderer.readRenderTargetPixels(target, 0, 0, width, height, pixels);
            const frame = () => { render(); read(); };
            // Warm the shader, geometry upload and readback path before collecting 13 frames.
            for (let i = 0; i < 6; ++i) frame();
            elapsed = [];
            for (let i = 0; i < samples; ++i) {
                const start = performance.now();
                frame();
                elapsed.push(performance.now() - start);
            }
            if (!pixels.some((byte, index) => index % 4 === 1 && byte > 40)) {
                throw new Error("The million-segment test drew no colored pixels");
            }
            if (worldBands) {
                if (renderer.info.render.calls !== 1) {
                    throw new Error("The offscreen fixture did not submit one line draw");
                }
                profile = await ProfileOffscreenFrames(renderer.getContext(), render, read, samples);
                if (capture) base64 = EncodeRgb(pixels, width, height);
            }
        }
        elapsed.sort((a, b) => a - b);
        return { revision: THREE.REVISION, width, height, count, samples,
            p50: elapsed[Math.floor(samples / 2)], p90: elapsed[Math.floor(samples * 0.9)],
            profile, base64 };
    } finally {
        target?.dispose();
        renderer.domElement.remove();
        material.dispose();
        geometry.dispose();
        renderer.dispose();
    }
}
