/**
 * @file three-wide-lines-bench.mjs
 * @brief Timed stock Three.js counterpart to the native million-segment fixture.
 */

import * as THREE from "three";
import { LineMaterial } from "three/addons/lines/LineMaterial.js";
import { LineSegments2 } from "three/addons/lines/LineSegments2.js";
import { LineSegmentsGeometry } from "three/addons/lines/LineSegmentsGeometry.js";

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
        const deadline = performance.now() + 5000;
        while (queries.some(query => !gl.getQueryParameter(query, gl.QUERY_RESULT_AVAILABLE))) {
            if (performance.now() >= deadline) throw new Error("Timed out collecting GPU elapsed queries");
            await animationFrame();
        }
        if (gl.getParameter(timer.GPU_DISJOINT_EXT) || gl.getError() !== gl.NO_ERROR) {
            throw new Error("WebGL2 GPU elapsed samples were invalidated");
        }
        const elapsed = queries.map(query => gl.getQueryParameter(query, gl.QUERY_RESULT) / 1e6);
        if (!elapsed.every(time => Number.isFinite(time) && time > 0)) {
            throw new Error("WebGL2 returned an invalid GPU elapsed time");
        }
        return elapsed;
    } finally {
        for (const query of queries) gl.deleteQuery(query);
    }
}

/**
 * @brief Time the pinned screen-width line fixture via GPU queries or synchronous RGBA readback.
 * @param {{spread?: boolean, gpu?: boolean, dashed?: boolean}} options Workload placement, timing and style.
 * @return {Promise<{revision: string, width: number, height: number, count: number, samples: number, p50: number, p90: number}>}
 * Native fixture dimensions and elapsed milliseconds.
 */
export async function BenchmarkWideLines({spread = false, gpu = false, dashed = false} = {}) {
    const width = 768, height = 512, count = 1_000_000, samples = 13;
    const positions = new Float32Array(6 * count);
    // Match the endpoints in BenchmarkWideLines() before starting the timer.
    for (let i = 0; i < count; ++i) {
        const band = spread ? Math.floor(i / 8192) % 16 : 0;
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
        worldUnits: false, dashed, dashSize: 1.25, gapSize: 0.875,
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
        let elapsed;
        if (gpu) {
            document.body.appendChild(renderer.domElement);
            elapsed = await TimeCanvasFrames(renderer.getContext(), render, samples);
            if (renderer.info.render.calls !== 1) throw new Error("The canvas fixture did not submit one line draw");
        } else {
            const pixels = new Uint8Array(width * height * 4);
            const frame = () => {
                render();
                renderer.readRenderTargetPixels(target, 0, 0, width, height, pixels);
            };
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
        }
        elapsed.sort((a, b) => a - b);
        return { revision: THREE.REVISION, width, height, count, samples,
            p50: elapsed[Math.floor(samples / 2)], p90: elapsed[Math.floor(samples * 0.9)] };
    } finally {
        target?.dispose();
        renderer.domElement.remove();
        material.dispose();
        geometry.dispose();
        renderer.dispose();
    }
}
