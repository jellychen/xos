/**
 * @file environment-rotation.mjs
 * @brief Run with THREE_DIRECTORY OUTPUT [PANORAMA.hdr] to generate r187 references and the native pose list.
 */

import { mkdir, readFile, writeFile } from "node:fs/promises";
import { createRequire } from "node:module";
import { join } from "node:path";

const { chromium } = createRequire(import.meta.url)(process.env.NXR_PLAYWRIGHT_MODULE ?? "playwright");
const [, , three, output, hdr] = process.argv;
if (!three || !output) throw new Error("Expected THREE_DIRECTORY OUTPUT [PANORAMA.hdr]");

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
    /*
     * Keep the numeric angles fixed while changing the order. The two maps use
     * different orders in every pose to detect accidentally shared state.
     */
    ...["XYZ", "XZY", "YXZ", "YZX", "ZXY", "ZYX"].map((order, i, orders) => [
        "order-" + order.toLowerCase(), tilt, [-0.63, 0.78, 0.41], 1, 1, 0, order, orders[5 - i],
    ]),
    ["pole", [0.73, half, -0.73], [-0.63, -half, -0.63]],
    ["axis", [1, 2, -3], [-3, 1, 2], 1, 1, 0, "axis", "axis", 1.27, -0.68],
    ["quaternion", [1, 3, -2], [-4, -2, 1], 1, 1, 0, "quat", "quat", 4, 3],
    ["reorder", tilt, tilt, 1, 1, 0, "reorder", "reorder"],
    ["restored", zero, zero],
].map(([id, light, sky, intensity = 1, background = 1, blur = 0,
        lightOrder = "XYZ", skyOrder = "XYZ", lightW = 0, skyW = 0]) =>
    ({ id, light, sky, intensity, background, blur, lightOrder, skyOrder, lightW, skyW }));

await mkdir(output, { recursive: true });
await writeFile(join(output, "poses.txt"), poses.map(pose =>
    [pose.id, ...pose.light, ...pose.sky, pose.intensity, pose.background, pose.blur,
     pose.lightOrder, pose.skyOrder, pose.lightW, pose.skyW].join(" ") + "\n").join(""));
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
    if (hdr) {
        const loader = await readFile(join(three, "examples/jsm/loaders/HDRLoader.js"), "utf8");
        sources.set("/HDRLoader.js", loader.replace("from 'three'", "from './three.module.js'"));
        sources.set("/sky.hdr", await readFile(hdr));
    }
    await page.route("**/*", route => {
        const path = new URL(route.request().url()).pathname;
        if (!sources.has(path)) return route.abort();
        return route.fulfill({
            contentType: path === "/" ? "text/html" : path === "/sky.hdr" ? "application/octet-stream" : "text/javascript",
            headers: { "Cross-Origin-Opener-Policy": "same-origin", "Cross-Origin-Embedder-Policy": "require-corp" },
            body: sources.get(path),
        });
    });
    await page.goto("http://127.0.0.1/");
    const result = await page.evaluate(async ({ poses, loadHdr }) => {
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
        let map;
        if (loadHdr) {
            const { HDRLoader } = await import("/HDRLoader.js");
            map = await new HDRLoader().loadAsync("/sky.hdr");
        } else {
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
            map = new THREE.DataTexture(pixels, 512, 256, THREE.RGBAFormat, THREE.FloatType);
            map.flipY = true;
            map.minFilter = map.magFilter = THREE.LinearFilter;
            map.needsUpdate = true;
        }
        map.mapping = THREE.EquirectangularReflectionMapping;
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
        /*
         * Convert inputs through r187 itself. Do not export the resolved Euler angles
         * to the native side, otherwise errors in axis or quaternion conversion go unseen.
         */
        function orient(target, values, mode, w) {
            if (mode === "axis") {
                const axis = new THREE.Vector3(...values).normalize();
                target.setFromQuaternion(new THREE.Quaternion().setFromAxisAngle(axis, w), "YXZ");
            } else if (mode === "quat") {
                target.setFromQuaternion(new THREE.Quaternion(...values, w).normalize(), "ZXY");
            } else if (mode === "reorder") {
                target.set(...values, "XYZ").reorder("YZX");
            } else {
                target.set(...values, mode);
            }
        }
        const images = {};
        for (const pose of poses) {
            orient(scene.environmentRotation, pose.light, pose.lightOrder, pose.lightW);
            orient(scene.backgroundRotation, pose.sky, pose.skyOrder, pose.skyW);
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
    }, { poses, loadHdr: !!hdr });
    for (const [id, bytes] of Object.entries(result.images)) {
        await writeFile(join(output, id + ".png"), Buffer.from(bytes, "base64"));
    }
    console.log(JSON.stringify({ driver: result.driver, ...result.timing }));
} finally {
    await browser.close();
}
