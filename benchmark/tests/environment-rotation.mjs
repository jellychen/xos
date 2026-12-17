/**
 * @file environment-rotation.mjs
 * @brief Run with THREE_DIRECTORY OUTPUT to generate r187 references and the native pose list.
 */

import { mkdir, readFile, writeFile } from "node:fs/promises";
import { createRequire } from "node:module";
import { join } from "node:path";

const { chromium } = createRequire(import.meta.url)(process.env.NXR_PLAYWRIGHT_MODULE ?? "playwright");
const [, , three, output] = process.argv;
if (!three || !output) throw new Error("Expected THREE_DIRECTORY OUTPUT");

const half = Math.PI / 2;
const zero = [0, 0, 0];
const tilt = [0.48, -0.96, 0.39];
const poses = [
    ["identity", zero, zero],
    ["east", [0, half, 0], [0, half, 0]],
    ["west", [0, -half, 0], [0, -half, 0]],
    ["south", [0, Math.PI, 0], [0, Math.PI, 0]],
    ["light-only", [0, 0.73, 0], zero],
    ["sky-only", zero, [0, -1.1, 0]],
    ["pitch", [half, 0, 0], [half, 0, 0]],
    ["roll", [0, 0, -half], [0, 0, -half]],
    ["tilt", tilt, tilt],
    ["split", tilt, [-0.64, 0.75, 0.22], 0.73, 0.51],
    ["blur", tilt, tilt, 0.66, 0.85, 0.55],
    ["dark", tilt, tilt, 0, 0.8],
    ["no-sky", tilt, tilt, 0.9, 0],
    ["restored", zero, zero],
].map(([id, light, sky, intensity = 1, background = 1, blur = 0]) =>
    ({ id, light, sky, intensity, background, blur }));

await mkdir(output, { recursive: true });
await writeFile(join(output, "poses.txt"), poses.map(pose =>
    [pose.id, ...pose.light, ...pose.sky, pose.intensity, pose.background, pose.blur].join(" ") + "\n").join(""));
const browser = await chromium.launch({
    executablePath: process.env.NXR_CHROMIUM,
    args: ["--use-gl=angle", "--use-angle=" + (process.env.NXR_REFERENCE_ANGLE ?? "default")],
});
try {
    const page = await browser.newPage();
    /*
     * Serve only the pinned distribution and the shared timing helper.
     * Isolated contexts expose sufficient clock precision for short frames.
     */
    const sources = new Map([
        ["/", "<!doctype html>"],
        ["/three.module.js", await readFile(join(three, "build", "three.module.js"))],
        ["/three.core.js", await readFile(join(three, "build", "three.core.js"))],
        ["/timing.js", await readFile(new URL("./three-frame-completion.mjs", import.meta.url))],
    ]);
    await page.route("**/*", route => {
        const path = new URL(route.request().url()).pathname;
        if (!sources.has(path)) return route.abort();
        return route.fulfill({
            contentType: path === "/" ? "text/html" : "text/javascript",
            headers: { "Cross-Origin-Opener-Policy": "same-origin", "Cross-Origin-Embedder-Policy": "require-corp" },
            body: sources.get(path),
        });
    });
    await page.goto("http://127.0.0.1/");
    const result = await page.evaluate(async poses => {
        const THREE = await import("/three.module.js");
        const { ProfileCompletedFrames } = await import("/timing.js");
        if (THREE.REVISION !== "187") throw new Error("Expected Three.js r187");
        const renderer = new THREE.WebGLRenderer({ antialias: false });
        renderer.setSize(640, 432);
        const gl = renderer.getContext();
        const info = gl.getExtension("WEBGL_debug_renderer_info");
        const driver = info && gl.getParameter(info.UNMASKED_RENDERER_WEBGL);
        if (!driver || /swiftshader|llvmpipe|software|warp/i.test(driver)) throw new Error("Hardware renderer required");
        const camera = new THREE.PerspectiveCamera(42, 640 / 432, 0.1, 100);
        camera.position.z = 6;
        const scene = new THREE.Scene();
        const pixels = new Float32Array(512 * 256 * 4);
        /*
         * Keep spatial frequencies low so PMREM kernel differences and
         * undersampling cannot hide a missing rotation or a swapped axis.
         */
        for (let y = 0; y < 256; y++) {
            const theta = Math.PI * (y + 0.5) / 256;
            for (let x = 0; x < 512; x++) {
                const phi = 2 * Math.PI * ((x + 0.5) / 512 - 0.5);
                pixels.set([0.5 + 0.42 * Math.sin(theta) * Math.cos(phi), 0.5 + 0.42 * Math.cos(theta),
                    0.5 + 0.42 * Math.sin(theta) * Math.sin(phi), 1], 4 * (y * 512 + x));
            }
        }
        const map = new THREE.DataTexture(pixels, 512, 256, THREE.RGBAFormat, THREE.FloatType);
        map.flipY = true;
        map.mapping = THREE.EquirectangularReflectionMapping;
        map.minFilter = map.magFilter = THREE.LinearFilter;
        map.needsUpdate = true;
        scene.environment = scene.background = map;
        const plane = new THREE.PlaneGeometry(1.26, 1.26);
        const sphere = new THREE.SphereGeometry(0.65, 64, 32);
        const materials = [
            new THREE.MeshLambertMaterial(),
            new THREE.MeshStandardMaterial({ metalness: 1, roughness: 0.05 }),
            new THREE.MeshStandardMaterial({ metalness: 1, roughness: 0.53 }),
            new THREE.MeshPhysicalMaterial({ roughness: 0.64, clearcoat: 1, clearcoatRoughness: 0.15 }),
        ];
        materials.forEach((material, index) => {
            for (const flat of [true, false]) {
                const mesh = new THREE.Mesh(flat ? plane : sphere, material);
                mesh.position.set(1.6 * index - 2.4, flat ? 0.83 : -0.83, 0);
                scene.add(mesh);
            }
        });
        const images = {};
        for (const pose of poses) {
            scene.environmentRotation.set(...pose.light);
            scene.backgroundRotation.set(...pose.sky);
            scene.environmentIntensity = pose.intensity;
            scene.backgroundIntensity = pose.background;
            scene.backgroundBlurriness = pose.blur;
            renderer.render(scene, camera);
            images[pose.id] = renderer.domElement.toDataURL().split(",")[1];
        }
        const timing = await ProfileCompletedFrames(gl, frame => {
            const phase = 0.03 * (frame + 1);
            scene.environmentRotation.set(0, phase, 0);
            scene.backgroundRotation.set(0, -phase, 0);
            renderer.render(scene, camera);
        }, 7, 100);
        renderer.dispose();
        return { driver, timing, images };
    }, poses);
    for (const [id, bytes] of Object.entries(result.images)) {
        await writeFile(join(output, id + ".png"), Buffer.from(bytes, "base64"));
    }
    console.log(JSON.stringify({ driver: result.driver, ...result.timing }));
} finally {
    await browser.close();
}
