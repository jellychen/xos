/**
 * @file three-raycast-bench.mjs
 * @brief Match the native dense picking benchmark using Three.js r187's core Raycaster.
 */

import { resolve } from "node:path";
import { pathToFileURL } from "node:url";

const [, , root] = process.argv;
if (process.argv.length !== 3) {
    throw new Error("Usage: node three-raycast-bench.mjs /path/to/three-r187");
}
const {
    DoubleSide, Mesh, MeshBasicMaterial, OrthographicCamera, PlaneGeometry, Raycaster, REVISION,
    Scene, Vector2,
} = await import(pathToFileURL(resolve(root, "build/three.module.js")));
if (REVISION !== "187") {
    throw new Error("Expected Three.js r187");
}

// Build the exact tessellation and bring world matrices up to date before timing. The native
// query walks its scene hierarchy during the measurement and receives the same camera input.
const cells = 512;
const scene = new Scene();
const camera = new OrthographicCamera(-2, 2, 2, -2, 0.1, 1000);
camera.position.z = 4;
camera.updateMatrixWorld();
scene.add(new Mesh(new PlaneGeometry(4, 4, cells, cells),
                   new MeshBasicMaterial({ side: DoubleSide })));
scene.updateMatrixWorld(true);

// Match the native fixture's Float32 pointer arithmetic and preserve authored face ordering.
const ray = new Raycaster();
const pointer = new Vector2();
const f32 = Math.fround;
const milliseconds = [];
let checksum = 0n;
for (let i = 0; i < 40; ++i) {
    pointer.set(
        f32(f32(-0.8) + f32(((i * 1237 + 11) % 1601) * f32(0.001))),
        f32(f32(-0.8) + f32(((i * 3511 + 23) % 1597) * f32(0.001))));
    ray.setFromCamera(pointer, camera);
    const start = performance.now();
    const hits = ray.intersectObject(scene);
    const elapsed = performance.now() - start;
    if (hits.length !== 1 || hits[0].faceIndex === undefined) {
        throw new Error("Reference ray did not hit a single face");
    }
    checksum = BigInt.asUintN(64, checksum * 1099511628211n + BigInt(hits[0].faceIndex));
    if (i >= 5) {
        milliseconds.push(elapsed);
    }
}
milliseconds.sort((a, b) => a - b);
const p50 = milliseconds[Math.floor(milliseconds.length / 2)];
console.log(`Three.js r187 on Node.js ${process.version}, ${2 * cells * cells} triangles, ` +
    `p50 ${p50.toFixed(5)} ms, checksum ${checksum}`);
