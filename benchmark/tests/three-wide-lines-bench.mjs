/**
 * @file three-wide-lines-bench.mjs
 * @brief Timed stock Three.js counterpart to the native million-segment fixture.
 */

import * as THREE from "three";
import { LineMaterial } from "three/addons/lines/LineMaterial.js";
import { LineSegments2 } from "three/addons/lines/LineSegments2.js";
import { LineSegmentsGeometry } from "three/addons/lines/LineSegmentsGeometry.js";

/**
 * @brief Time warmed offscreen screen-width line rendering and synchronous RGBA readback.
 * @param {boolean} spread Distribute consecutive segments across sixteen View-width bands.
 * @return {{revision: string, width: number, height: number, count: number, samples: number, p50: number, p90: number}}
 * Native fixture dimensions and elapsed milliseconds.
 */
export function BenchmarkWideLines(spread = false) {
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
        worldUnits: false, dashed: false, alphaToCoverage: true, transparent: true,
        premultipliedAlpha: true, depthWrite: false });
    const scene = new THREE.Scene();
    scene.add(new LineSegments2(geometry, material));
    const camera = new THREE.OrthographicCamera(0, width, height, 0, 0.1, 20);
    camera.position.z = 4;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const pixels = new Uint8Array(width * height * 4);
    const frame = () => {
        renderer.render(scene, camera);
        renderer.readRenderTargetPixels(target, 0, 0, width, height, pixels);
    };
    try {
        renderer.setSize(width, height, false);
        renderer.setRenderTarget(target);
        // Warm the shader, geometry upload and readback path before collecting 13 frames.
        for (let i = 0; i < 6; ++i) frame();
        const elapsed = [];
        for (let i = 0; i < samples; ++i) {
            const start = performance.now();
            frame();
            elapsed.push(performance.now() - start);
        }
        if (!pixels.some((byte, index) => index % 4 === 1 && byte > 40)) {
            throw new Error("The million-segment test drew no colored pixels");
        }
        elapsed.sort((a, b) => a - b);
        return { revision: THREE.REVISION, width, height, count, samples,
            p50: elapsed[Math.floor(samples / 2)], p90: elapsed[Math.floor(samples * 0.9)] };
    } finally {
        target.dispose();
        material.dispose();
        geometry.dispose();
        renderer.dispose();
    }
}
