/**
 * @file three-official-soldier-pose.mjs
 * @brief Compare the pinned Soldier skin topology and animated deformation without a GPU.
 */

import { readFile } from "node:fs/promises";
import { join, resolve } from "node:path";
import { pathToFileURL } from "node:url";
import { runInNewContext } from "node:vm";
import { AddOfficialExampleAssets, officialSoldierCaptureFrames } from "./three-official-example.mjs";
import { CompareSkinState, DescribeSkin } from "./three-skin-state.mjs";

/**
 * @brief Run the pinned example's controls and timing hook against the real r187 GLB loader.
 * @param {string} root Root of the Three.js r187 checkout.
 * @return {Promise<Map<number, string>>} Stock mesh and pose records at the acceptance ticks.
 */
async function CaptureReferencePoses(root) {
    const pagePath = "/examples/webgl_animation_skinning_blending.html";
    const assetPath = "/examples/models/gltf/Soldier.glb";
    const assets = new Map(["three.module.js", "three.core.js"].map(name =>
        ["/three/" + name, { file: join(root, "build", name) }]));
    await AddOfficialExampleAssets(assets, root, "soldier");
    const THREE = await import(pathToFileURL(assets.get("/build/three.module.js").file));
    const { GLTFLoader } = await import(pathToFileURL(join(root, "examples/jsm/loaders/GLTFLoader.js")));
    if (THREE.REVISION !== "187") throw new Error("Soldier pose comparison requires Three.js r187");

    // The pinned GLB embeds its images. Stub their decode in this process because skinning only
    // needs the geometry, bone bindings and animation tracks produced by GLTFLoader.
    globalThis.self ??= globalThis;
    globalThis.ProgressEvent ??= class ProgressEvent {};
    globalThis.createImageBitmap ??= async () => ({ width: 1, height: 1, close() {} });
    const bytes = assets.get(assetPath).body;
    const modelData = bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
    const gltf = await new GLTFLoader().parseAsync(modelData, "");

    const module = assets.get(pagePath).body.match(/<script type="module">([\s\S]*?)<\/script>/)?.[1];
    if (!module || !/\binit\(\);/.test(module)) {
        throw new Error("The pinned Soldier example has no recognized entry point");
    }
    // Supply the same loaded scene and actions to the original control functions. The draw hook
    // only has to refresh world matrices to expose the skin state at that exact frame.
    const bootstrap = `
        model = gltf.scene;
        scene = new THREE.Scene();
        scene.add(model);
        camera = new THREE.PerspectiveCamera();
        renderer = cpuRenderer;
        mixer = new THREE.AnimationMixer(model);
        idleAction = mixer.clipAction(gltf.animations[0]);
        walkAction = mixer.clipAction(gltf.animations[3]);
        runAction = mixer.clipAction(gltf.animations[1]);
        actions = [idleAction, walkAction, runAction];
        createPanel();
        activateAllActions();
        window.soldierRunStarted = () => runAction.isRunning();
    `;
    const control = { listen: () => control, onChange: () => control };
    const folder = { add: () => control, open() {} };
    const context = {
        THREE, gltf, window: {}, GUI: class { addFolder() { return folder; } },
        cpuRenderer: {
            setAnimationLoop() {}, getContext: () => null,
            render(scene) { scene.updateMatrixWorld(true); },
        },
    };
    runInNewContext(module.replace(/^\s*import .*;$/gm, "").replace(/\binit\(\);/, bootstrap),
        context, { filename: pagePath });
    const example = context.window.nxrOfficialExample;
    if (!example.ready()) throw new Error("The reference Soldier actions did not initialize");
    const poses = new Map(officialSoldierCaptureFrames.map(frame => {
        example.render(frame);
        return [frame, DescribeSkin(gltf.scene, THREE)];
    }));
    if (!context.window.soldierRunStarted()) {
        throw new Error("Reference Soldier walk did not reach the loop to start running");
    }
    return poses;
}

const [site, directory] = process.argv.slice(2);
if (!site || !directory) {
    throw new Error("Usage: node benchmark/tests/three-official-soldier-pose.mjs THREE_R187 NATIVE_SKIN_DIRECTORY");
}
const reference = await CaptureReferencePoses(resolve(site));
for (const [frame, expected] of reference) {
    try {
        const actual = await readFile(join(directory, frame + ".skin"), "utf8");
        const measured = CompareSkinState(expected, actual);
        console.log(`Soldier frame ${frame}: ${JSON.stringify(measured)}`);
    } catch (error) {
        throw new Error(`Soldier frame ${frame}: ${error.message}`, { cause: error });
    }
}
