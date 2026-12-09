/**
 * @file three-hdr-environment.mjs
 * @brief Render the native HDR environment fixture through stock Three.js WebGL.
 */

import * as THREE from "three";
import { UltraHDRLoader } from "three/addons/loaders/UltraHDRLoader.js";
import { OutputPass } from "three/addons/postprocessing/OutputPass.js";
import { ProfileCompletedFrames } from "/frame-completion.mjs";

/**
 * @brief Measure the HDR sphere scene and optionally return its centered display pixels.
 * @param {boolean} capture Whether to read the centered frame after timing.
 * @param {boolean} background Whether to use the panorama as the visible background.
 * @return {Promise<object>} Completed frame timings and an optional top-down RGB capture.
 */
export async function BenchmarkHdrEnvironment(capture, background) {
    const width = 512, height = 256, warmup = 20, samples = 100;
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera(35, width / height, 0.1, 1000);
    camera.position.z = 5.7;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    renderer.setClearColor(0x000000, 1);
    renderer.toneMapping = THREE.ReinhardToneMapping;
    renderer.outputColorSpace = THREE.SRGBColorSpace;
    const hdr = new THREE.WebGLRenderTarget(width, height, { type: THREE.HalfFloatType });
    const display = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const output = new OutputPass();
    const sphere = new THREE.SphereGeometry(0.82, 48, 24);
    const materials = [];
    try {
        // Stock WebGL generates its PMREM during the warm-up, ahead of all measured frames.
        scene.environment = await new UltraHDRLoader().loadAsync("/environment.jpg");
        scene.environment.mapping = THREE.EquirectangularReflectionMapping;
        if (background) scene.background = scene.environment;
        for (const [x, metalness, roughness] of [[-1.9, 1, 0], [0, 1, 0.66], [1.9, 0, 1]]) {
            const material = new THREE.MeshStandardMaterial({ metalness, roughness });
            materials.push(material);
            const mesh = new THREE.Mesh(sphere, material);
            mesh.position.x = x;
            scene.add(mesh);
        }
        // Both renderers use a linear half-float scene and a separate display transform.
        const render = () => {
            renderer.setRenderTarget(hdr);
            renderer.render(scene, camera);
            renderer.autoClear = false;
            output.render(renderer, display, hdr);
            renderer.autoClear = true;
        };
        const timings = [];
        // The native benchmark renders the same view at both resolutions with no pixel copy.
        for (const [frameWidth, frameHeight] of [[width, height], [1920, 960]]) {
            hdr.setSize(frameWidth, frameHeight);
            display.setSize(frameWidth, frameHeight);
            const timing = await ProfileCompletedFrames(renderer.getContext(), index => {
                camera.position.x = 0.22 * Math.sin(0.093 * index);
                camera.lookAt(0, 0, 0);
                render();
            }, warmup, samples);
            timings.push({ width: frameWidth, height: frameHeight, ...timing });
        }
        let frame;
        if (capture) {
            hdr.setSize(width, height);
            display.setSize(width, height);
            camera.position.x = 0;
            camera.lookAt(0, 0, 0);
            render();
            const rgba = new Uint8Array(width * height * 4);
            renderer.readRenderTargetPixels(display, 0, 0, width, height, rgba);
            const pixels = new Uint8Array(width * height * 3);
            // WebGL reads from the bottom row. The native PPM starts with the top row.
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const first = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(first, first + 3), (y * width + x) * 3);
                }
            }
            frame = { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
        }
        return { samples, revision: THREE.REVISION, frame, timings };
    } finally {
        scene.environment?.dispose();
        for (const material of materials) material.dispose();
        sphere.dispose();
        output.dispose();
        display.dispose();
        hdr.dispose();
        renderer.dispose();
    }
}
