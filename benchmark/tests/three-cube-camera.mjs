/**
 * @file three-cube-camera.mjs
 * @brief Render the live reflection fixture with the stock Three.js r187 CubeCamera.
 */

import * as THREE from "three";

/**
 * @brief Build a front-facing plate with its fixture's explicit normals.
 */
function Plate(center, x, y, normal) {
    const geometry = new THREE.BufferGeometry();
    const corners = [[-1, -1], [1, -1], [1, 1], [-1, 1]].flatMap(([u, v]) =>
        center.clone().addScaledVector(x, u).addScaledVector(y, v).toArray());
    geometry.setAttribute("position", new THREE.Float32BufferAttribute(corners, 3));
    geometry.setAttribute("normal", new THREE.Float32BufferAttribute(
        Array.from({ length: 4 }, () => normal.toArray()).flat(), 3));
    geometry.setIndex([0, 1, 2, 0, 2, 3]);
    return geometry;
}

/**
 * @brief Render a scene and capture linear RGB rows with a top-left origin.
 */
function ReadFrame(renderer, target, scene, camera) {
    const { width, height } = target;
    renderer.setRenderTarget(target);
    renderer.render(scene, camera);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = [];
    renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
    for (let y = height - 1; y >= 0; --y) {
        for (let x = 0; x < width; ++x) {
            const offset = (y * width + x) * 4;
            pixels.push(rgba[offset], rgba[offset + 1], rgba[offset + 2]);
        }
    }
    return { width, height, revision: THREE.REVISION, pixels };
}

/**
 * @brief Dispose the uniquely owned geometry and each shared material in the fixture.
 */
function ReleaseFixtures(scenes) {
    const materials = new Set();
    for (const scene of scenes) {
        scene.traverse(node => {
            if (!node.isMesh) return;
            node.geometry.dispose();
            materials.add(node.material);
        });
    }
    for (const material of materials) material.dispose();
}

/**
 * @brief Render the initial and refreshed environment with identical camera settings.
 * @returns {object[]} Top-down linear RGB captures in sample order.
 */
export function CaptureCubeCamera() {
    if (THREE.REVISION !== "187") throw new Error("Cube camera parity requires Three.js r187");
    const color = (r, g, b) => new THREE.Color(r, g, b);
    const vectors = input => input.map(([x, y, z]) => new THREE.Vector3(x, y, z));
    const axes = vectors([[1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1]]);
    const columns = vectors([[0, 0, -1], [0, 0, 1], [1, 0, 0], [1, 0, 0], [1, 0, 0], [-1, 0, 0]]);
    const rows = vectors([[0, -1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1], [0, -1, 0], [0, -1, 0]]);
    const wallColors = [
        color(.78, .12, .09), color(.19, .66, .18), color(.13, .36, .87),
        color(.79, .58, .15), color(.65, .20, .73), color(.08, .67, .69),
    ];
    const room = new THREE.Scene();
    const display = new THREE.Scene();
    const cube = new THREE.WebGLCubeRenderTarget(32);
    const capture = new THREE.CubeCamera(.1, 20, cube);
    const mount = new THREE.Group();
    const origin = new THREE.Vector3(.13, .07, -.10);
    mount.position.copy(origin);
    mount.add(capture);
    room.add(mount);
    const mark = new THREE.MeshBasicMaterial({ color: color(.92, .85, .72) });
    const blocked = new THREE.MeshBasicMaterial({ color: color(1, 0, 1) });
    const lambert = new THREE.MeshLambertMaterial({ envMap: cube.texture, combine: THREE.MixOperation });
    const phong = new THREE.MeshPhongMaterial({ envMap: cube.texture, combine: THREE.MixOperation });
    const viewer = new THREE.Vector3(0, 0, 1);
    for (const [face, axis] of axes.entries()) {
        const column = columns[face];
        const row = rows[face];
        const center = origin.clone().addScaledVector(axis, 4);
        const normal = axis.clone().negate();
        room.add(new THREE.Mesh(
            Plate(center, column.clone().multiplyScalar(4), row.clone().multiplyScalar(4), normal),
            new THREE.MeshBasicMaterial({ color: wallColors[face] })));
        room.add(new THREE.Mesh(
            Plate(center.clone().addScaledVector(axis, -.01).addScaledVector(column, 1.12)
                .addScaledVector(row, 1.12), column.clone().multiplyScalar(.60),
            row.clone().multiplyScalar(.60), normal), mark));
        const hidden = new THREE.Mesh(Plate(origin.clone().addScaledVector(axis, 2), column, row, normal), blocked);
        hidden.layers.set(1);
        room.add(hidden);
        for (let strip = 0; strip < 2; ++strip) {
            const ray = strip === 0 ? axis.clone() :
                axis.clone().addScaledVector(column, .28).addScaledVector(row, .28).normalize();
            const normal = ray.add(viewer);
            if (normal.lengthSq() > 0) normal.normalize();
            else normal.set(1, 0, 0);
            display.add(new THREE.Mesh(Plate(new THREE.Vector3(face * 2 - 5, strip === 0 ? 1 : -1, 0),
                new THREE.Vector3(.8, 0, 0), new THREE.Vector3(0, .8, 0), normal),
            strip === 0 ? lambert : phong));
        }
    }
    const width = 384, height = 128;
    const camera = new THREE.OrthographicCamera(-6, 6, 2, -2, .1, 20);
    camera.position.z = 5;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    renderer.setClearColor(0);

    /** @brief Commit the stock cube update before sampling all twelve reflection cards. */
    const render = () => {
        room.updateMatrixWorld(true);
        capture.update(renderer, room);
        return ReadFrame(renderer, target, display, camera);
    };
    try {
        const before = render();
        mount.position.x += .24;
        mark.color = color(.22, .53, .81);
        return [before, render()];
    } finally {
        ReleaseFixtures([room, display]);
        cube.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Use the stock renderer's automatic PMREM with the matching live lighting scene.
 * @param {boolean} measure Whether to time sustained capture, render and readback.
 * @returns {object} Initial and repainted reflection frames plus optional warm timings.
 */
export function CaptureCubeEnvironment(measure = false) {
    if (THREE.REVISION !== "187") throw new Error("Live environment parity requires Three.js r187");
    const radiance = new THREE.Scene();
    radiance.background = new THREE.Color(.08, .11, .16);
    const panel = new THREE.Mesh(
        Plate(new THREE.Vector3(.10, -.16, 3), new THREE.Vector3(-.70, 0, 0),
            new THREE.Vector3(0, .64, 0), new THREE.Vector3(0, 0, -1)),
        new THREE.MeshBasicMaterial({ color: new THREE.Color(.98, .51, .22) }));
    radiance.add(panel);

    const display = new THREE.Scene();
    const cube = new THREE.WebGLCubeRenderTarget(32, {
        type: THREE.HalfFloatType,
        generateMipmaps: true,
        minFilter: THREE.LinearMipmapLinearFilter,
    });
    display.environment = cube.texture;
    const capture = new THREE.CubeCamera(.1, 20, cube);
    radiance.add(capture);
    const roughnesses = [0, .16, .32, .56, .82, 1];
    for (const [i, roughness] of roughnesses.entries()) {
        const x = i * 2 - 5;
        const card = (y, normal) => Plate(new THREE.Vector3(x, y, 0),
            new THREE.Vector3(.78, 0, 0), new THREE.Vector3(0, .78, 0), normal);
        display.add(new THREE.Mesh(card(1, new THREE.Vector3(0, 0, 1)),
            new THREE.MeshStandardMaterial({ color: 0xffffff, metalness: 1, roughness })));
        display.add(new THREE.Mesh(card(-1, new THREE.Vector3(.05, -.02, 1).normalize()),
            new THREE.MeshPhysicalMaterial({
                color: new THREE.Color(.24, .54, .72), roughness: .72,
                clearcoat: .85, clearcoatRoughness: roughness,
            })));
    }
    const camera = new THREE.OrthographicCamera(-6, 6, 2, -2, .1, 20);
    camera.position.z = 5;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(384, 128);
    try {
        radiance.updateMatrixWorld(true);
        capture.update(renderer, radiance);
        const initial = ReadFrame(renderer, target, display, camera);
        panel.material.color.setRGB(.21, .63, .94);
        capture.update(renderer, radiance);
        const frames = [initial, ReadFrame(renderer, target, display, camera)];
        if (!measure) return { frames };
        const samples = [];
        const pixels = new Uint8Array(target.width * target.height * 4);
        for (let i = 0; i < 30; ++i) {
            if (i % 2 === 0) panel.material.color.setRGB(.98, .51, .22);
            else panel.material.color.setRGB(.21, .63, .94);
            const start = performance.now();
            capture.update(renderer, radiance);
            renderer.setRenderTarget(target);
            renderer.render(display, camera);
            renderer.readRenderTargetPixels(target, 0, 0, target.width, target.height, pixels);
            const elapsed = performance.now() - start;
            if (i >= 6) samples.push(elapsed);
        }
        samples.sort((a, b) => a - b);
        return { frames, timing: { p50: 0.5 * (samples[11] + samples[12]), p95: samples[22] } };
    } finally {
        ReleaseFixtures([radiance, display]);
        cube.dispose();
        target.dispose();
        renderer.dispose();
    }
}
