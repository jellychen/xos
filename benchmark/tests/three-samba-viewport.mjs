/**
 * @file three-samba-viewport.mjs
 * @brief Capture the display-referred WebGL counterpart of the embedded Michelle UI fixture.
 */

import { mkdir, readFile, writeFile } from "node:fs/promises";
import { createRequire } from "node:module";
import { join, resolve, sep } from "node:path";
import { fileURLToPath } from "node:url";

const require = createRequire(import.meta.url);
const { chromium } = require(process.env.NXR_PLAYWRIGHT_MODULE ?? "playwright");
const [release, model, output, size = "960x800"] = process.argv.slice(2);
const [width, height] = size.split("x").map(Number);
if (!release || !model || !output || !/^[1-9]\d*x[1-9]\d*$/.test(size)
    || width > 8192 || height > 8192) {
    throw new Error("Usage: node three-samba-viewport.mjs THREE_R187_DIRECTORY Michelle.glb OUTPUT [WIDTHxHEIGHT]");
}
const browser = await chromium.launch({
    executablePath: process.env.NXR_CHROMIUM,
    args: process.platform === "darwin" ? ["--use-gl=angle", "--use-angle=metal"] : [],
});
try {
    const page = await browser.newPage();
    const modules = new Map(["three-model-scenes.mjs", "three-skin-state.mjs"].map(name =>
        ["/" + name, fileURLToPath(new URL(name, import.meta.url))]));
    await page.route("http://samba.local/**", async route => {
        const path = new URL(route.request().url()).pathname;
        if (path === "/") {
            const imports = { three: "/build/three.module.js", "three/addons/": "/examples/jsm/" };
            await route.fulfill({ contentType: "text/html",
                body: '<script type="importmap">' + JSON.stringify({ imports }) + '</script>' });
            return;
        }
        if (path === "/model.glb") {
            await route.fulfill({ contentType: "model/gltf-binary", body: await readFile(model) });
            return;
        }
        const file = modules.get(path) ?? resolve(release, "." + path);
        if (!modules.has(path) && !(file.startsWith(resolve(release) + sep) && path.endsWith(".js"))) {
            await route.abort();
            return;
        }
        await route.fulfill({ contentType: "text/javascript", body: await readFile(file) });
    });
    await page.goto("http://samba.local/");
    const result = await page.evaluate(async ({ width, height }) => {
        const THREE = await import("three");
        const { GLTFLoader } = await import("three/addons/loaders/GLTFLoader.js");
        const { BuildStudioPanorama } = await import("/three-model-scenes.mjs");
        if (THREE.REVISION !== "187") throw new Error("Expected Three.js r187");
        const { scene: character, animations } = await new GLTFLoader().loadAsync("/model.glb");
        const scene = new THREE.Scene();
        scene.add(character);
        scene.environment = BuildStudioPanorama();
        const key = new THREE.DirectionalLight(new THREE.Color(1, 0.9, 0.8), 2.8);
        key.position.set(2, 4, 5);
        const fill = new THREE.DirectionalLight(new THREE.Color(0.57, 0.73, 1), 0.85);
        fill.position.set(-2, 3, 3);
        scene.add(key, fill, new THREE.AmbientLight(new THREE.Color(0.72, 0.81, 1), 0.6));
        const camera = new THREE.PerspectiveCamera(38, width / height, 0.1, 50);
        camera.position.set(0.65, 1.3, 3.05);
        camera.lookAt(0, 0.86, 0);
        const mixer = new THREE.AnimationMixer(character);
        mixer.clipAction(THREE.AnimationClip.findByName(animations, "SambaDance")).play();
        const renderer = new THREE.WebGLRenderer({ alpha: true, antialias: false });
        renderer.setSize(width, height, false);
        renderer.outputColorSpace = THREE.SRGBColorSpace;
        const gl = renderer.getContext();
        const info = gl.getExtension("WEBGL_debug_renderer_info");
        const driver = info ? gl.getParameter(info.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER);
        try {
            /*
             * Keep the direct lights fixed. The control uses the first pose to isolate
             * the studio contribution without changing the camera or model materials.
             */
            const frames = {};
            for (const [name, time, intensity] of [
                ["pose-0", 0.25, 1.2],
                ["pose-1", 1.25, 1.2],
                ["ibl-off", 0.25, 0],
            ]) {
                scene.environmentIntensity = intensity;
                mixer.setTime(time);
                renderer.render(scene, camera);
                frames[name] = renderer.domElement.toDataURL("image/png").split(",")[1];
            }
            return { frames, driver };
        } finally {
            scene.environment.dispose();
            renderer.dispose();
        }
    }, { width, height });
    await mkdir(output, { recursive: true });
    for (const [name, data] of Object.entries(result.frames)) {
        await writeFile(join(output, name + ".png"), Buffer.from(data, "base64"));
    }
    console.log("Three.js r187 WebGL: " + result.driver);
} finally {
    await browser.close();
}
