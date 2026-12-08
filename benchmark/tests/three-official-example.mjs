/**
 * @file three-official-example.mjs
 * @brief Capture and time original Three.js r187 pages at deterministic animation poses.
 */

import { createHash } from "node:crypto";
import { readFile } from "node:fs/promises";
import { join } from "node:path";

/**
 * @brief One-based ticks shared by image capture and reference skin-state sampling.
 */
export const officialCaptureFrames = Object.freeze([1, 44, 98]);

const examples = {
    cube: {
        name: "webgl_geometry_cube",
        sha256: "022a3727ba58f70020ab9a48ac27d510e4881426f75db6d5838f044e1ed18430",
        asset: {
            relative: "textures/crate.gif", mime: "image/gif",
            sha256: "a890f0a89eadc083cb39bfbe597c1395d7acf47a19f673b5643d4a9c174ea52f",
        },
        ready: "Boolean(mesh.material.map.image?.complete)",
        prepare: "",
        render: `
            mesh.rotation.set((frame - 1) * 0.005, (frame - 1) * 0.01, 0);
            animate();
        `,
    },
    "rect-area": {
        name: "webgl_lights_rectarealight",
        sha256: "0f376a50d0d98bdbf3567f1686736feb2e6f747084e59d0639aa27088eef0c39",
        addons: ["libs/stats.module.js", "controls/OrbitControls.js", "helpers/RectAreaLightHelper.js",
            "lights/RectAreaLightUniformsLib.js", "lights/RectAreaLightTexturesLib.js"],
        ready: "true",
        prepare: "timer.getDelta = () => 1 / 60; stats.update = () => {};",
        render: `
            const before = (frame - 1) / 60;
            rectLight1.rotation.y = -before;
            rectLight2.rotation.y = before * 0.5;
            rectLight3.rotation.y = before;
            animation();
        `,
    },
    soldier: {
        name: "webgl_animation_skinning_blending",
        sha256: "f258936939ce2940dad1f8f21e6a9fba70edea5dd4a7327a51e93c77b113d8f8",
        asset: {
            relative: "models/gltf/Soldier.glb", mime: "model/gltf-binary",
            sha256: "dfb230fc1f942f259dd00281a1186953ad602fc5d69067ce63e24b2aa439736b",
        },
        addons: ["libs/stats.module.js", "libs/lil-gui.module.min.js", "loaders/GLTFLoader.js",
            "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"],
        ready: "Boolean(model && actions && mixer)",
        prepare: "let nxrTick = 0;",
        render: `
            if (nxrTick === 0 || frame <= nxrTick) {
                // The original GLTFLoader callback enables its loop after the page script loads.
                renderer.setAnimationLoop(null);
                deactivateAllActions();
                mixer.setTime(0);
                setWeight(idleAction, 1);
                idleAction.play();
                nxrTick = 0;
            }
            while (nxrTick < frame) {
                if (++nxrTick === 30) {
                    walkAction.play();
                    settings['from idle to walk']();
                }
                mixer.update(1 / 60);
            }
            // Time the actual scene and animation. GUI and Stats only update the HTML overlay.
            renderer.render(scene, camera);
        `,
    },
};

/**
 * @brief Register the original page, modules and assets with its deterministic capture hook.
 * @param {Map<string, object>} assets Path-to-response table used by the loopback reference server.
 * @param {string} root Three.js r187 source checkout.
 * @param {"cube" | "rect-area" | "soldier"} kind Example selected by the caller.
 */
export async function AddOfficialExampleAssets(assets, root, kind) {
    const { name, sha256, prepare, ready, render, asset, addons = [] } = examples[kind];
    const path = `/examples/${name}.html`;
    const bytes = await readFile(join(root, "examples", name + ".html"));
    const hash = data => createHash("sha256").update(data).digest("hex");
    if (hash(bytes) !== sha256) throw new Error(`Expected the stock r187 page ${name}`);
    const source = bytes.toString("utf8");
    const moduleEnd = source.lastIndexOf("</script>");
    if (moduleEnd < 0) throw new Error("The official example has no module script");
    // Keep the original renderer and animation code. Freeze its event loop and select
    // the previous pose explicitly so navigation speed cannot change the measured tick.
    const hook = `
        renderer.setAnimationLoop(null);
        ${prepare}
        window.nxrOfficialExample = {
            revision: THREE.REVISION,
            ready: () => ${ready},
            render: frame => { ${render} },
            gl: renderer.getContext(),
        };
    `;
    assets.set(path, {
        mime: "text/html", body: source.slice(0, moduleEnd) + hook + source.slice(moduleEnd),
    });
    assets.set("/examples/main.css", {
        mime: "text/css", file: join(root, "examples", "main.css"),
    });
    for (const module of ["three.module.js", "three.core.js"]) {
        assets.set("/build/" + module, assets.get("/three/" + module));
    }
    if (asset) {
        const body = await readFile(join(root, "examples", asset.relative));
        if (hash(body) !== asset.sha256) {
            throw new Error(`Expected the original r187 asset ${asset.relative}`);
        }
        assets.set("/examples/" + asset.relative, { mime: asset.mime, body });
    }
    for (const addon of addons) {
        assets.set("/examples/jsm/" + addon, {
            mime: "text/javascript", file: join(root, "examples", "jsm", addon),
        });
    }
}

/**
 * @brief Capture the stock 4× MSAA canvas or measure GPU completion for 100 frames.
 * @param {import("playwright").Page} page Playwright page sharing the reference server.
 * @param {"cube" | "rect-area" | "soldier"} kind Example selected by the caller.
 * @param {boolean} benchmark Whether to time the frame sequence instead of copying the canvas.
 * @return {Promise<object[]>} Zero captures for timing, or one RGB sheet of the three poses.
 */
export async function ReferenceOfficialFrames(page, kind, benchmark) {
    const { name } = examples[kind];
    await page.setViewportSize({ width: 640, height: 432 });
    await page.goto(new URL(`/examples/${name}.html`, page.url()).href);
    await page.waitForFunction(() => window.nxrOfficialExample?.ready());
    await page.evaluate(() => {
        const { gl, revision } = window.nxrOfficialExample;
        if (revision !== "187" || gl.drawingBufferWidth !== 640 ||
            gl.drawingBufferHeight !== 432 || gl.getParameter(gl.SAMPLES) !== 4) {
            throw new Error("Official comparison requires r187 and a 640×432 4× MSAA buffer");
        }
    });
    if (benchmark) {
        const { frameP50, frameP95 } = await page.evaluate(async () => {
            const { ProfileCompletedFrames } = await import("/frame-completion.mjs");
            const { gl, render } = window.nxrOfficialExample;
            return ProfileCompletedFrames(gl, index => render(index + 1), 7, 100);
        });
        console.log(`Three.js r187 ${name} (640×432, 4× MSAA)`);
        console.log(`Update to GPU completion p50 ${frameP50.toFixed(6)} ms, p95 `
            + `${frameP95.toFixed(6)} ms (100 frames)`);
        return [];
    }
    const capture = await page.evaluate(frameNumbers => {
        const { gl, render, revision } = window.nxrOfficialExample;
        const width = gl.drawingBufferWidth;
        const height = gl.drawingBufferHeight;
        const rgba = new Uint8Array(width * height * 4);
        const rgb = new Uint8Array(width * height * frameNumbers.length * 3);
        let destination = 0;
        for (const index of frameNumbers) {
            render(index);
            gl.readPixels(0, 0, width, height, gl.RGBA, gl.UNSIGNED_BYTE, rgba);
            for (let y = height - 1; y >= 0; --y) {
                for (let x = 0; x < width; ++x) {
                    const source = (y * width + x) * 4;
                    rgb[destination++] = rgba[source];
                    rgb[destination++] = rgba[source + 1];
                    rgb[destination++] = rgba[source + 2];
                }
            }
        }
        if (gl.getError() !== gl.NO_ERROR) throw new Error("Official example pixel capture failed");
        const chunks = [];
        for (let i = 0; i < rgb.length; i += 16384) {
            chunks.push(String.fromCharCode(...rgb.subarray(i, i + 16384)));
        }
        return { revision, width, height: height * frameNumbers.length, pixels: btoa(chunks.join("")) };
    }, officialCaptureFrames);
    return [{ ...capture, pixels: Buffer.from(capture.pixels, "base64") }];
}
