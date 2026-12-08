/**
 * @file three-rect-area.mjs
 * @brief Render the stock Three.js r187 rect-area fixture with linear output.
 */

import * as THREE from "three";
import { RectAreaLightUniformsLib } from "three/addons/lights/RectAreaLightUniformsLib.js";

/**
 * @brief Capture the authored area-light scene in the same orientation as native readback.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Linear RGB frame.
 */
export function CaptureRectAreaLights() {
    const width = 384, height = 156;
    const scene = new THREE.Scene();
    const camera = new THREE.OrthographicCamera(-3.2, 3.2, 1.3, -1.3, 0.1, 20);
    camera.position.z = 5;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const rgb = (r, g, b) => new THREE.Color(r, g, b);
    const background = new THREE.Mesh(new THREE.PlaneGeometry(7, 3), new THREE.MeshBasicMaterial({
        color: rgb(16 / 255, 24 / 255, 32 / 255),
    }));
    background.position.z = -0.5;
    scene.add(background);
    const panel = new THREE.PlaneGeometry(1.4, 1.78);
    const materials = [
        new THREE.MeshStandardMaterial({ color: rgb(0.61, 0.34, 0.18), roughness: 0.73 }),
        new THREE.MeshStandardMaterial({ color: rgb(0.58, 0.73, 0.83),
            roughness: 0.15, metalness: 1 }),
        new THREE.MeshPhysicalMaterial({ color: rgb(0.27, 0.50, 0.64),
            roughness: 0.49, clearcoat: 0.87, clearcoatRoughness: 0.14 }),
        new THREE.MeshPhongMaterial({ color: rgb(0.67, 0.48, 0.25) }),
    ];
    const angles = [0.11, -0.14, 0.16, -0.06];
    for (let i = 0; i < materials.length; ++i) {
        const card = new THREE.Mesh(panel, materials[i]);
        card.position.x = -2.4 + 1.6 * i;
        card.rotation.y = angles[i];
        scene.add(card);
    }
    RectAreaLightUniformsLib.init();
    const key = new THREE.RectAreaLight(rgb(1, 0.62, 0.37), 2.6, 2.3, 0.7);
    key.position.set(-1.3, 0.75, 2.1);
    key.lookAt(-0.6, 0.1, 0);
    const mount = new THREE.Group();
    mount.rotation.z = 0.26;
    const fill = new THREE.RectAreaLight(rgb(0.36, 0.62, 1), 1.6, 0.7, 1.5);
    fill.position.set(1.4, -0.45, 1.5);
    fill.lookAt(0.4, 0, 0);
    mount.add(fill);
    scene.add(key, mount);
    try {
        renderer.setRenderTarget(target);
        renderer.render(scene, camera);
        const rgba = new Uint8Array(width * height * 4);
        renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
        const pixels = new Uint8Array(width * height * 3);
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const source = ((height - 1 - y) * width + x) * 4;
                const output = (y * width + x) * 3;
                pixels[output]     = rgba[source];
                pixels[output + 1] = rgba[source + 1];
                pixels[output + 2] = rgba[source + 2];
            }
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        background.geometry.dispose();
        background.material.dispose();
        for (const material of materials) material.dispose();
        panel.dispose();
        target.dispose();
        renderer.dispose();
    }
}
