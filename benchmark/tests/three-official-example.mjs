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

/**
 * @brief The Soldier sequence also captures the walk-to-run fade triggered by a loop event.
 */
export const officialSoldierCaptureFrames = Object.freeze([...officialCaptureFrames, 130]);

// Reuse the same pinned HDR radiance for the original glass and anisotropic metal samples.
const royalEsplanade = {
    relative: "textures/equirectangular/royal_esplanade_2k.hdr.jpg", mime: "image/jpeg",
    sha256: "b05a664c5fb022ddc6104f253a6684570e99876d30b41a220c8dea4482df6d64",
};

/**
 * @brief Move the stock camera around the stock OrbitControls target at prescribed input ticks.
 * @param {number[]} eye Authored camera position before the initial controls update.
 * @param {string} azimuth Expression in terms of the one-based frame, in radians.
 * @return {string} Hook evaluated inside the original page module.
 */
function LampOrbit(eye, azimuth) {
    return `
        controls.autoRotate = false;
        const target = controls.target;
        const angle = ${azimuth};
        const x = ${eye[0]} - target.x, z = ${eye[2]} - target.z;
        camera.position.set(target.x + x * Math.cos(angle) + z * Math.sin(angle), ${eye[1]},
                            target.z + z * Math.cos(angle) - x * Math.sin(angle));
        controls.update();
        renderer.render(scene, camera);
    `;
}

// Both original glTF pages use the same pinned Draco worker and binary.
const gltfDraco = [{
    relative: "jsm/libs/draco/gltf/draco_wasm_wrapper.js", mime: "text/javascript",
    sha256: "8bb2952d2ba7d67e1414f8df819410cb0434a666be53f671fff75f68843d76f6",
}, {
    relative: "jsm/libs/draco/gltf/draco_decoder.wasm", mime: "application/wasm",
    sha256: "a680d927bed9cb864ddbd63521868891af2bfbe755092761b4837487618df8ac",
}];

/**
 * @brief Freeze the animation clock and seed only the authored geometry stream.
 * @param {string} source SHA-256 verified r187 page, including its original rendering loop.
 * @return {string} Deterministic page with the original geometry, lighting and shaders.
 */
function BufferSource(source) {
    const seeded = source.replace(/const (?:particles|triangles) = \d+;/, declaration => `
        let seed = 187;
        const coordinate = () => ((seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0) / 4294967296);
        ${declaration}`);
    return seeded.replaceAll("Math.random()", "coordinate()")
        .replace("Date.now() * 0.001", "(window.nxrTick ?? 0) / 60");
}

const bufferPoints = {
    samples: 0,
    addons: ["libs/stats.module.js"],
    ready: "points.geometry.attributes.position.count === 500000",
    deterministicSource: BufferSource,
    prepare: "",
    render: "window.nxrTick = frame; animate();",
};

const examples = {
    "texture-tga": {
        name: "webgl_loader_texture_tga",
        sha256: "71ada14e4ae1f42fc9c95af6820cc70349255d17db431a6bd1cccd40a0f2ebf5",
        addons: ["libs/stats.module.js", "controls/OrbitControls.js", "loaders/TGALoader.js"],
        assets: [
            { relative: "textures/crate_color8.tga", mime: "image/x-tga",
              sha256: "b3c7ca4ea77ecd215f086dc5bea152e183e202c108aa77982130efa3eaed8d9d" },
            { relative: "textures/crate_grey8.tga", mime: "image/x-tga",
              sha256: "6ae83da1bc71f79c03b8bf87bfff664a8b81847297806bb2cf12ef96d29588fa" },
        ],
        ready: "scene.children.filter(o => o.isMesh && o.material.map.image.width === 256).length === 2",
        prepare: "",
        render: `
            const angle = (frame - 1) * 0.0025;
            camera.position.set(5 * Math.sin(angle), 1, 5 * Math.cos(angle));
            camera.lookAt(0, 0, 0);
            animate();
        `,
    },
    "texture-rotation": {
        name: "webgl_materials_texture_rotation",
        sha256: "07b2a844ac657c4324fc0b6bc1ba3e7418f74f1447c36dd8d6bc4fd2b483b74a",
        samples: 0,
        addons: ["libs/lil-gui.module.min.js", "controls/OrbitControls.js"],
        assets: [{ relative: "textures/uv_grid_opengl.jpg", mime: "image/jpeg",
            sha256: "909d9a1eb2a5d5de9d221a5e8de4e9119d409decddf522d48896bd51523d354d" }],
        ready: "Boolean(mesh && mesh.material.map.image?.complete)",
        prepare: "",
        render: `
            API.rotation = Math.PI / 4 + (frame - 1) * 0.005;
            updateUvTransform();
            render();
        `,
    },
    "buffer-procedural": {
        name: "webgl_buffergeometry_attributes_none",
        sha256: "d5d13458ca905ce2c50170b9c34b0808571cb9a9e324da4f98c965f8600f15fb",
        ready: "mesh.geometry.drawRange.count === 30000",
        prepare: "",
        render: "animate(frame * 1000 / 60);",
    },
    "buffer-alpha": {
        name: "webgl_buffergeometry",
        sha256: "7a4ac8162786e2a3e7ceefe0a07434f5c4d5afab790b5dd2462d68211fd0122d",
        addons: ["libs/stats.module.js"],
        ready: "mesh.geometry.attributes.position.count === 480000",
        deterministicSource: BufferSource,
        prepare: "",
        render: "window.nxrTick = frame; animate();",
    },
    "buffer-uint": {
        name: "webgl_buffergeometry_uint",
        sha256: "a638b634348ecbd8f4c5fcf0889d04dab6c950e652569cab2486429f206dc457",
        addons: ["libs/stats.module.js"],
        ready: "mesh.geometry.attributes.position.count === 1500000",
        deterministicSource: BufferSource,
        prepare: "",
        render: "window.nxrTick = frame; animate();",
    },
    "buffer-indexed": {
        name: "webgl_buffergeometry_indexed",
        sha256: "4370368307e79fcc83c43df84ba2c5f8a2624c66c8e653c8f63ae560801fc827",
        addons: ["libs/stats.module.js", "libs/lil-gui.module.min.js"],
        ready: "mesh.geometry.index.count === 600",
        deterministicSource: BufferSource,
        prepare: "",
        render: "window.nxrTick = frame; animate();",
    },
    "buffer-points": {
        ...bufferPoints,
        name: "webgl_buffergeometry_points",
        sha256: "ab181dd67b2e7199f062af3d83a62f425a493c88afeb3751c83d55ac5304e52f",
    },
    "buffer-interleaved": {
        ...bufferPoints,
        name: "webgl_buffergeometry_points_interleaved",
        sha256: "4351a7405346edf378b97a562d415b39cf11986881858bb9718e2bf7d11c1fbe",
    },
    obj: {
        name: "webgl_loader_obj",
        sha256: "76118733c2a7e048e3380801b8a6a4e86fce09cb61c4942ddcf9001b6f5572a7",
        assets: [
            {
                relative: "models/obj/male02/male02.obj", mime: "text/plain",
                sha256: "6e521dceb9cf5b0d9b375c607364f23c7a9db7d56a135f2a74c2da698b7671b3",
            },
            {
                relative: "models/obj/male02/male02.mtl", mime: "text/plain",
                sha256: "a1d2f6df681197208221b74e6c32d74207a38fb84119ed55452998ed24b0e8ce",
            },
            {
                relative: "models/obj/male02/01_-_Default1noCulling.JPG", mime: "image/jpeg",
                sha256: "3259a89133a08c2063a565b3eaaa442ba9b9521117ffdddc88d4ae7079b05803",
            },
            {
                relative: "models/obj/male02/male-02-1noCulling.JPG", mime: "image/jpeg",
                sha256: "672bbeb356bbe8a1e30790412573e6794fd2adf69ebc38bbdf090ab811141ab3",
            },
            {
                relative: "models/obj/male02/orig_02_-_Defaul1noCulling.JPG", mime: "image/jpeg",
                sha256: "303095f93c5f72c65a744e4ab47fe967332a69ea4b4206b8cefcae13cf5a2291",
            },
        ],
        addons: ["loaders/MTLLoader.js", "loaders/OBJLoader.js", "controls/OrbitControls.js"],
        ready: `Boolean(renderer && scene && (() => {
            let pending = false;
            scene.traverse(node => {
                const materials = Array.isArray(node.material) ? node.material : [node.material];
                pending ||= materials.some(material => material?.map &&
                    (!material.map.image?.complete || !material.map.image.naturalWidth));
            });
            return !pending;
        })())`,
        prepare: "",
        // Keep the original MTL renderer and camera-mounted light while prescribing the orbit.
        render: `
            const angle = (frame - 1) * 0.0025;
            camera.position.set(2.5 * Math.sin(angle), 0, 2.5 * Math.cos(angle));
            animate();
        `,
    },
    afterimage: {
        name: "webgl_postprocessing_afterimage",
        sha256: "756d8a42b4ab624feffa2d6f3a538239033ccf03766410dd8dcf90f6e31796d0",
        samples: 0,
        addons: ["libs/lil-gui.module.min.js", "postprocessing/EffectComposer.js",
            "postprocessing/RenderPass.js", "postprocessing/AfterimagePass.js",
            "postprocessing/OutputPass.js", "postprocessing/ShaderPass.js",
            "postprocessing/MaskPass.js", "postprocessing/Pass.js",
            "shaders/AfterimageShader.js", "shaders/CopyShader.js", "shaders/OutputShader.js"],
        ready: "Boolean(composer)",
        prepare: "let nxrTick = 0;",
        // Replay every tick so the history at each capture matches the original loop.
        render: `
            if (frame <= nxrTick) {
                // Benchmark warmup reuses the renderer as it returns to the first camera tick.
                nxrTick = 0;
                mesh.rotation.set(0, 0, 0);
            }
            while (nxrTick < frame) {
                animate();
                nxrTick++;
            }
        `,
        scale: "composer.setPixelRatio(ratio);",
    },
    horse: {
        name: "webgl_morphtargets_horse",
        sha256: "7b3cbce8efbebdd90df29f8a4019ce0a203959004b8f5c8b97381acd1c3d840f",
        samples: 0,
        assets: [{
            relative: "models/gltf/Horse.glb", mime: "model/gltf-binary",
            sha256: "bebaa4a60ba373317e25bf20f049f26ad0f5c86d4731ab67d46eb8c93c920947",
        }],
        addons: ["libs/stats.module.js", "loaders/GLTFLoader.js", "utils/BufferGeometryUtils.js",
            "utils/SkeletonUtils.js"],
        ready: "Boolean(mixer)",
        prepare: "",
        // Keep the stock pose update and substitute deterministic 60 Hz input times.
        render: `
            theta = (frame - 1) * 0.1;
            prevTime = frame * 1000 / 60;
            mixer.setTime(frame / 60);
            const clock = Date.now;
            try {
                Date.now = () => prevTime;
                render();
            } finally {
                Date.now = clock;
            }
        `,
    },
    "gltf-instancing": {
        name: "webgl_loader_gltf_instancing",
        sha256: "d0a5ccd5df8fb32dc9a17f2aa6ac2c29ac0ddb6b1d472fae90ec66d7f9891296",
        assets: [royalEsplanade,
            {
                relative: "models/gltf/DamagedHelmet/glTF-instancing/DamagedHelmetGpuInstancing.gltf",
                mime: "model/gltf+json",
                sha256: "09ccbc68473fe7f32fd65a78f506edf79a4b8306f5cba7097d8d9ef00f5aa070",
            },
            {
                relative: "models/gltf/DamagedHelmet/glTF-instancing/GpuInstancingRotation.bin",
                mime: "application/octet-stream",
                sha256: "f4d2726aa7ba9b5721fa1bae96bba6f72c093c98fe0b5bdb962aa9ebe3bc5036",
            },
            {
                relative: "models/gltf/DamagedHelmet/glTF-instancing/GpuInstancingScale.bin",
                mime: "application/octet-stream",
                sha256: "db25d49dc1f5006a73862b9871891997a9d3bf9ba19f7fc9268c62d2aba983b2",
            },
            {
                relative: "models/gltf/DamagedHelmet/glTF-instancing/GpuInstancingTranslation.bin",
                mime: "application/octet-stream",
                sha256: "8d8eb81f44671e2290a236548431d3f8e2df26183aa2c207166874caf3142ad1",
            },
            {
                relative: "models/gltf/DamagedHelmet/glTF/DamagedHelmet.bin",
                mime: "application/octet-stream",
                sha256: "61b33ead6aa3de23f39f02aaf0965bc3988575716a768f45b15d5ea3fb783fdf",
            },
            {
                relative: "models/gltf/DamagedHelmet/glTF/Default_AO.jpg",
                mime: "image/jpeg",
                sha256: "7024051b65ed2ead8d24ebc9bd5ea61d4c21639a57b15dab29870668bcc6b90f",
            },
            {
                relative: "models/gltf/DamagedHelmet/glTF/Default_albedo.jpg",
                mime: "image/jpeg",
                sha256: "2dc95e87aeb0cd7c8a65ef0eb8b23212388da0534ca379811427a9a8780511f5",
            },
            {
                relative: "models/gltf/DamagedHelmet/glTF/Default_emissive.jpg",
                mime: "image/jpeg",
                sha256: "dd0057989f22f93a4ab796d06ebf85a7c12fbfae1d59a86ae8b0c54770dc1159",
            },
            {
                relative: "models/gltf/DamagedHelmet/glTF/Default_metalRoughness.jpg",
                mime: "image/jpeg",
                sha256: "0f05e7ffbeaa974f7d2c83436b04109969966d64ab188cbc3a19a265a0a69ae0",
            },
            {
                relative: "models/gltf/DamagedHelmet/glTF/Default_normal.jpg",
                mime: "image/jpeg",
                sha256: "f253ba09a90a86ffd8a807dc45d7953111f8b3421e15d7a21d1e915b01dd33c1",
            },
        ],
        addons: ["controls/OrbitControls.js", "loaders/GLTFLoader.js", "loaders/UltraHDRLoader.js",
            "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"],
        ready: "Boolean(renderer && scene.environment && scene.children.length)",
        prepare: "",
        render: `
            const angle = (frame - 1) * 0.0025;
            camera.position.set(-0.90 * Math.cos(angle) - 0.89 * Math.sin(angle), 0.41,
                                -0.89 * Math.cos(angle) + 0.90 * Math.sin(angle));
            camera.lookAt(0, 0.25, 0);
            render();
        `,
    },
    "gltf-avif": {
        name: "webgl_loader_gltf_avif",
        sha256: "f6b3e0d31c97a7e78333ea7255ca249f112f82e56704ab7680f98a772f6b3f61",
        assets: [{
            relative: "models/gltf/AVIFTest/forest_house.glb", mime: "model/gltf-binary",
            sha256: "d7e567c978c1b266744e20f8418f29e90591e38a2bd6fdb5220c3b9eed91a137",
        }, ...gltfDraco],
        addons: ["controls/OrbitControls.js", "loaders/DRACOLoader.js", "loaders/GLTFLoader.js",
            "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"],
        ready: "Boolean(renderer && scene.children.length)",
        prepare: "",
        // Apply the same camera drag to the original scene at each one-based frame.
        render: `
            const angle = (frame - 1) * 0.0025;
            camera.position.set(1.5 * Math.cos(angle) + 9 * Math.sin(angle), 4,
                                9 * Math.cos(angle) - 1.5 * Math.sin(angle));
            camera.lookAt(0, 2, 0);
            render();
        `,
    },
    "morph-box": {
        name: "webgl_morphtargets",
        sha256: "2a5cbfd0de2950224c2ce792d09b87536e0b606031112e552db81d4a2157a006",
        addons: ["libs/lil-gui.module.min.js", "controls/OrbitControls.js"],
        ready: "Boolean(mesh && mesh.morphTargetInfluences.length === 2)",
        prepare: "",
        render: `
            const t = (frame - 1) % 194 / 97;
            mesh.morphTargetInfluences[0] = Math.abs(Math.sin(Math.PI * t));
            mesh.morphTargetInfluences[1] = 1 - Math.abs(t - 1);
            renderer.render(scene, camera);
        `,
    },
    "morph-sphere": {
        name: "webgl_morphtargets_sphere",
        sha256: "a55e9abd43d38d768a4e2794597c8d18942baed688ce6d67fc9ed596cfd876e6",
        assets: [{
            relative: "models/gltf/AnimatedMorphSphere/glTF/AnimatedMorphSphere.gltf", mime: "model/gltf+json",
            sha256: "3513fe07ad24f9a8bbb47a961d2d7474b5ff22dbbf87f9273e5982562ced2aee",
        }, {
            relative: "models/gltf/AnimatedMorphSphere/glTF/AnimatedMorphSphere.bin", mime: "application/octet-stream",
            sha256: "ce13772de449d2c577cc960bc5f74a7c572e886c15046c73eb028023f9c7d167",
        }, {
            relative: "textures/sprites/disc.png", mime: "image/png",
            sha256: "1f3816715f028ac32065a10f40f5ef218b4efc67eb46f0d908a8d503f25b69cb",
        }],
        addons: ["loaders/GLTFLoader.js", "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js",
            "controls/OrbitControls.js"],
        samples: 0,
        ready: "Boolean(mesh && mesh.children.some(n => n.isPoints && n.material.map.image?.complete))",
        prepare: "timer.getDelta = () => 0;",
        render: `
            mesh.rotation.y = frame / 120;
            mesh.morphTargetInfluences[1] = 1 - Math.abs(frame % 240 / 120 - 1);
            render();
        `,
    },
    "morph-robot": {
        name: "webgl_animation_skinning_morph",
        sha256: "f91f205125aba93ca5c248415c96f68366a410e68a41b0aa601e8cb89de46e1a",
        assets: [{
            relative: "models/gltf/RobotExpressive/RobotExpressive.glb", mime: "model/gltf-binary",
            sha256: "047f5e5fb3bb6d378bd1df16ca6137f2a596c99b3a1b5690b4020c05aaf6f319",
        }],
        addons: ["loaders/GLTFLoader.js", "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js",
            "libs/lil-gui.module.min.js", "libs/stats.module.js"],
        ready: "Boolean(face && mixer && face.morphTargetDictionary.Surprised !== undefined)",
        prepare: "",
        render: `
            mixer.setTime(frame / 60);
            face.morphTargetInfluences[face.morphTargetDictionary.Surprised] =
                1 - Math.abs(frame % 196 / 98 - 1);
            renderer.render(scene, camera);
        `,
    },
    "morph-face": {
        name: "webgl_morphtargets_face",
        sha256: "61f1b2210d4591d7be198275299e602f0e18181d06d1766d1441ac0de13d5ad5",
        assets: [{
            relative: "models/gltf/facecap.glb", mime: "model/gltf-binary",
            sha256: "6bfce6d0fcbb5839f5102b79733007859fef7c5df6d9eb49e2264542810b5f64",
        }, {
            relative: "jsm/libs/basis/basis_transcoder.js", mime: "text/javascript",
            sha256: "8478b5b6d6b74e7d3082b89f6417321d8d1dc0307f2b30d4484bb11b441696a1",
        }, {
            relative: "jsm/libs/basis/basis_transcoder.wasm", mime: "application/wasm",
            sha256: "6cf17dc889352c42e9acf8897107978d127005fe3386c36a0e3845e27967630a",
        }],
        addons: ["loaders/GLTFLoader.js", "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js",
            "libs/lil-gui.module.min.js", "libs/stats.module.js", "controls/OrbitControls.js",
            "libs/meshopt_decoder.module.js", "environments/RoomEnvironment.js", "loaders/KTX2Loader.js",
            "utils/WorkerPool.js", "libs/ktx-parse.module.js", "libs/zstddec.module.js", "math/ColorSpaces.js"],
        ready: "Boolean(mixer)",
        prepare: "controls.update();",
        render: `
            mixer.setTime(frame / 60);
            renderer.render(scene, camera);
        `,
    },
    "camera-array": {
        name: "webgl_camera_array",
        sha256: "481047a13ecb55c4ce578d881d256998167aa143a713322c78e4d631dd02a780",
        samples: 0,
        ready: "Boolean(renderer && mesh && camera.cameras.length === 36)",
        prepare: "",
        render: `
            mesh.rotation.set((frame - 1) * 0.005, 0, (frame - 1) * 0.01);
            animate();
        `,
    },
    helpers: {
        name: "webgl_helpers",
        sha256: "8c7fe346aeb456b512ea32bdbdbe10e59a251ba4c8dbf7a26e8154ce6b961bcf",
        assets: [{
            relative: "models/gltf/LeePerrySmith/LeePerrySmith.glb", mime: "model/gltf-binary",
            sha256: "402b8a8ac9f03232e6d64b5962929703a069daf99d3c49ac8eb0e48bedc9c576",
        }],
        addons: ["loaders/GLTFLoader.js", "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js",
            "helpers/VertexNormalsHelper.js", "helpers/VertexTangentsHelper.js"],
        samples: 0,
        ready: "Boolean(renderer && vnh && vth)",
        prepare: "let nxrTime = 0;",
        deterministicSource: source => source.replace("performance.now() * 0.0003", "nxrTime * 0.0003"),
        render: `
            nxrTime = frame * 1000 / 60;
            animate();
        `,
    },
    cube: {
        name: "webgl_geometry_cube",
        sha256: "022a3727ba58f70020ab9a48ac27d510e4881426f75db6d5838f044e1ed18430",
        assets: [{
            relative: "textures/crate.gif", mime: "image/gif",
            sha256: "a890f0a89eadc083cb39bfbe597c1395d7acf47a19f673b5643d4a9c174ea52f",
        }],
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
    transmission: {
        name: "webgl_materials_physical_transmission",
        sha256: "53574f462a5578c31e7add5506415f78ddd0deaa68a71cad4bc993319b198060",
        assets: [royalEsplanade],
        addons: ["controls/OrbitControls.js", "libs/lil-gui.module.min.js",
            "loaders/UltraHDRLoader.js"],
        ready: "Boolean(renderer && mesh)",
        prepare: "",
        // Start at the original pose and move only the existing roughness and thickness controls.
        render: `
            mesh.material.roughness = (frame - 1) * 0.005;
            mesh.material.thickness = (frame - 1) * 0.02;
            render();
        `,
    },
    "gltf-transmission": {
        name: "webgl_loader_gltf_transmission",
        sha256: "6a604abcba0a092dbdff61e19eb897aa58b869e19534e20f3e0b308fed6cb704",
        assets: [royalEsplanade, {
            relative: "models/gltf/IridescentDishWithOlives.glb", mime: "model/gltf-binary",
            sha256: "98a6db7fbc0b90b9807fd57189e8cf71642672ee0301609b0aabcc28c698f29f",
        }, ...gltfDraco],
        addons: ["controls/OrbitControls.js", "loaders/DRACOLoader.js",
            "loaders/GLTFLoader.js", "loaders/UltraHDRLoader.js",
            "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"],
        ready: "Boolean(mixer && scene.environment && scene.children.length)",
        prepare: "",
        // Sample the animated cover and orbit at timestamps independent of page startup.
        render: `
            const tick = frame - 1;
            const angle = tick * Math.PI / 2400;
            mixer.setTime(tick / 60);
            camera.position.set(0.7 * Math.sin(angle), 0.4, 0.7 * Math.cos(angle));
            camera.lookAt(controls.target);
            renderer.render(scene, camera);
        `,
    },
    "gltf-anisotropy": {
        name: "webgl_loader_gltf_anisotropy",
        sha256: "aeabd8b5985d438afc60f72f83f6495e47b744ce32f8160ac7724ce38b6361b8",
        assets: [royalEsplanade, {
            relative: "models/gltf/AnisotropyBarnLamp.glb", mime: "model/gltf-binary",
            sha256: "3068f5b617a63816aefb76a0154f22fde7a664ecd4bb29e7a530bd2dc77a0099",
        }],
        addons: ["controls/OrbitControls.js", "loaders/GLTFLoader.js", "loaders/UltraHDRLoader.js",
            "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"],
        ready: "Boolean(scene?.environment && scene.children.length)",
        // The pose hook renders explicitly. Remove the input listener to submit one frame.
        prepare: "controls.removeEventListener('change', render);",
        render: LampOrbit([-0.35, -0.2, 0.35], "(frame - 1) * 0.0025"),
    },
    "gltf-iridescence": {
        name: "webgl_loader_gltf_iridescence",
        sha256: "6f0d8183c62d8746870bd3d65532c75acc2e20c84930b7ac9d5ff67b5b7d72d6",
        assets: [{
            relative: "textures/equirectangular/venice_sunset_1k.hdr", mime: "application/octet-stream",
            sha256: "0e72ed46b5316cb5fb67fc81ff85b024a09146fd89ef3811a8d2299647ada118",
        }, {
            relative: "models/gltf/IridescenceLamp.glb", mime: "model/gltf-binary",
            sha256: "60e991ad33985c7b2b3af1d8a0d0f62e1e2d1f3c05f5d8f0aabfb8db6b70be30",
        }],
        addons: ["controls/OrbitControls.js", "loaders/GLTFLoader.js", "loaders/HDRLoader.js",
            "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"],
        ready: "Boolean(scene?.environment && scene.children.length)",
        prepare: "",
        // The initial controls.update() already rotates the authored eye by one stock tick.
        render: LampOrbit([0.35, 0.05, 0.35], "frame * Math.PI / 3600"),
    },
    "gltf-dispersion": {
        name: "webgl_loader_gltf_dispersion",
        sha256: "6822f939b081ebb4a99d49c74491a5e56f19704046fc0270dbbc7feee276726a",
        assets: [{
            relative: "models/gltf/DispersionTest.glb", mime: "model/gltf-binary",
            sha256: "bb7710e6eaeb1c81fc5f62000ed014689e4bd8ef300c3f9e3a08b2a6db821be7",
        }],
        addons: ["controls/OrbitControls.js", "environments/RoomEnvironment.js",
            "loaders/GLTFLoader.js", "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"],
        ready: "Boolean(renderer && scene.environment && scene.children.length)",
        prepare: "",
        // The page's controls are scoped to init(). Move the same camera around its zero target.
        render: `
            const angle = (frame - 1) * 0.0025;
            camera.position.set(0.1 * Math.cos(angle) + 0.15 * Math.sin(angle), 0.05,
                                0.15 * Math.cos(angle) - 0.1 * Math.sin(angle));
            camera.lookAt(0, 0, 0);
            render();
        `,
    },
    "gltf-sheen": {
        name: "webgl_loader_gltf_sheen",
        sha256: "b4b191f40cfe8b327da443119d95aa1ea43d5a9aa5a1b389be9e87cca9981ee5",
        assets: [{
            relative: "models/gltf/SheenChair.glb", mime: "model/gltf-binary",
            sha256: "07c80216eb5d57fc9d4148e1e14a69e19d3436eca1af33590d8d36c04957ffd4",
        }],
        addons: ["controls/OrbitControls.js", "environments/RoomEnvironment.js",
            "libs/lil-gui.module.min.js", "loaders/GLTFLoader.js", "utils/BufferGeometryUtils.js",
            "utils/SkeletonUtils.js"],
        ready: "Boolean(scene?.environment && scene.getObjectByName('SheenChair_fabric'))",
        prepare: "",
        render: LampOrbit([-0.75, 0.7, 1.25], "(frame - 1) * 0.0025"),
    },
    "instancing-dynamic": {
        name: "webgl_instancing_dynamic",
        sha256: "1bb7cdf50e4d63065ec00435aa3f912fbc6329ffdfa104118ca557cf91593d92",
        assets: [{
            relative: "textures/edge3.jpg", mime: "image/jpeg",
            sha256: "ca3f16b403df2dfcf9e6e5e1f302b2f8f563d0ce73fa588d9a598d9477cb8b2c",
        }],
        addons: ["environments/RoomEnvironment.js", "libs/tween.module.js"],
        ready: "Boolean(mesh.material.map.image?.naturalWidth)",
        // Replace the example's three direct random inputs and its wall-clock transition timer.
        // The captured ticks finish before the first scheduled transition at three seconds.
        deterministicSource: source => source.replace(
            "const amount = 100;",
            `let nxrRandomState = 0x4e585231;
            const nxrRandom = () => {
                nxrRandomState = (Math.imul(nxrRandomState, 1664525) + 1013904223) >>> 0;
                return nxrRandomState / 4294967296;
            };
            const amount = 100;`
        ).replaceAll("Math.random()", "nxrRandom()")
            .replace("setInterval( startTween, 3000 );", ""),
        prepare: "let nxrTime = 0; timer.getElapsed = () => nxrTime;",
        render: `
            nxrTime = frame / 60;
            // The page sets this axis after lookAt(), so restore the previous tick.
            camera.up.x = Math.sin(((frame - 1) / 60) / 400);
            animate();
        `,
    },
    "instancing-morph": {
        name: "webgl_instancing_morph",
        sha256: "d0dc5d19cbfcf0e85dc98f831cf0c14613bdb2f1a03b11fd3df84750a734ca7b",
        assets: [{
            relative: "models/gltf/Horse.glb", mime: "model/gltf-binary",
            sha256: "bebaa4a60ba373317e25bf20f049f26ad0f5c86d4731ab67d46eb8c93c920947",
        }],
        addons: ["lights/SunLight.js", "lights/SunLightShadow.js", "libs/stats.module.js",
            "loaders/GLTFLoader.js", "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"],
        ready: "Boolean(mesh && mixer && dummy)",
        // Seed only the original placements, colors and Float32 animation phase offsets.
        deterministicSource: source => source.replace(
            "const offset = 5000;",
            `let nxrRandomState = 0x4e585231;
            const nxrRandom = () => {
                nxrRandomState = (Math.imul(nxrRandomState, 1664525) + 1013904223) >>> 0;
                return nxrRandomState / 4294967296;
            };
            const offset = 5000;`
        ).replaceAll("Math.random()", "nxrRandom()"),
        prepare: `let nxrTime = 0; timer.getElapsed = () => nxrTime;
            ${process.env.NXR_REFERENCE_MORPH_NO_SHADOWS === "1" ?
                "renderer.shadowMap.enabled = false;" : ""}`,
        render: "nxrTime = frame / 60; render();",
    },
    "instancing-performance": {
        name: "webgl_instancing_performance",
        sha256: "241ca59d6decbeb027fb17a13a89b364c626141bbb18fabda594a832e7514e2d",
        assets: [{
            relative: "models/json/suzanne_buffergeometry.json", mime: "application/json",
            sha256: "8aa6f692a08b2ec0991b7903914cfa3154e2f553a4ca72ca3fb5d7e6c16f839f",
        }],
        addons: ["libs/stats.module.js", "libs/lil-gui.module.min.js", "controls/OrbitControls.js",
            "utils/BufferGeometryUtils.js"],
        ready: "scene.children.some(child => child.isInstancedMesh && child.count === api.count)",
        // Seed the page's placements and the original Quaternion.random without changing
        // other library random consumers or swapping out the example's scene and renderer.
        deterministicSource: source => source.replace("const randomizeMatrix =", `
            let nxrRandomState = 0x4e585231;
            const nxrRandom = () => {
                nxrRandomState = (Math.imul(nxrRandomState, 1664525) + 1013904223) >>> 0;
                return nxrRandomState / 4294967296;
            };
            const randomizeMatrix =`
        ).replaceAll("Math.random()", "nxrRandom()").replace("quaternion.random();", `
            const previousRandom = Math.random;
            try { Math.random = nxrRandom; quaternion.random(); }
            finally { Math.random = previousRandom; }`),
        prepare: "controls.autoRotate = false; stats.update = () => {};",
        render: `
            const angle = -frame * (4 * Math.PI / 3600);
            camera.position.set(30 * Math.sin(angle), 0, 30 * Math.cos(angle));
            animate();
        `,
    },
    "animation-multiple": {
        name: "webgl_animation_multiple",
        sha256: "3cdb9eab9ff00e70a511e8e6b89cb38415e00eca384ddaaa99f83dba1c1167e8",
        assets: [{
            relative: "models/gltf/Soldier.glb", mime: "model/gltf-binary",
            sha256: "dfb230fc1f942f259dd00281a1186953ad602fc5d69067ce63e24b2aa439736b",
        }],
        addons: ["libs/lil-gui.module.min.js", "loaders/GLTFLoader.js",
            "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"],
        ready: "Boolean(renderer && mixers.length === 3)",
        prepare: "let nxrTick = 0;",
        render: `
            if (frame <= nxrTick) {
                for (const mixer of mixers) mixer.setTime(0);
                nxrTick = 0;
            }
            const delta = (frame - nxrTick) / 60;
            for (const mixer of mixers) mixer.update(delta);
            nxrTick = frame;
            renderer.render(scene, camera);
        `,
    },
    soldier: {
        name: "webgl_animation_skinning_blending",
        sha256: "f258936939ce2940dad1f8f21e6a9fba70edea5dd4a7327a51e93c77b113d8f8",
        assets: [{
            relative: "models/gltf/Soldier.glb", mime: "model/gltf-binary",
            sha256: "dfb230fc1f942f259dd00281a1186953ad602fc5d69067ce63e24b2aa439736b",
        }],
        addons: ["libs/stats.module.js", "libs/lil-gui.module.min.js", "loaders/GLTFLoader.js",
            "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"],
        frames: officialSoldierCaptureFrames,
        ready: "Boolean(model && actions && mixer)",
        prepare: `
            let nxrTick = 0, nxrRunDue = false;
            const nxrWalkLoop = event => {
                if (event.action === walkAction) {
                    mixer.removeEventListener('loop', nxrWalkLoop);
                    nxrRunDue = true;
                }
            };
        `,
        render: `
            if (nxrTick === 0 || frame <= nxrTick) {
                // The original GLTFLoader callback enables its loop after the page script loads.
                renderer.setAnimationLoop(null);
                mixer.removeEventListener('loop', nxrWalkLoop);
                deactivateAllActions();
                mixer.setTime(0);
                setWeight(idleAction, 1);
                idleAction.play();
                nxrTick = 0;
                nxrRunDue = false;
            }
            while (nxrTick < frame) {
                if (++nxrTick === 30) {
                    walkAction.play();
                    settings['from idle to walk']();
                }
                if (nxrTick === 65) mixer.addEventListener('loop', nxrWalkLoop);
                mixer.update(1 / 60);
                if (nxrRunDue) {
                    nxrRunDue = false;
                    // Start after the boundary pose has committed, matching the native callback.
                    runAction.play();
                    executeCrossFade(walkAction, runAction, 2.5);
                }
            }
            // Time the actual scene and animation. GUI and Stats only update the HTML overlay.
            renderer.render(scene, camera);
        `,
    },
};

/**
 * @brief Resolve an official example option against the original-page registry.
 * @param {string|undefined} option The first reference CLI option.
 * @return {{kind: string, benchmark: boolean}|undefined} A registered fixture with its mode.
 */
export function ParseOfficialExampleFlag(option) {
    if (!option?.startsWith("--official-")) return undefined;
    const name = option.slice("--official-".length);
    const benchmark = name.endsWith("-bench");
    const kind = benchmark ? name.slice(0, -"-bench".length) : name;
    return Object.hasOwn(examples, kind) ? { kind, benchmark } : undefined;
}

/**
 * @brief Share the selected capture ticks with the pixel comparison.
 * @param {string} kind Key of an example selected by ParseOfficialExampleFlag.
 * @return {readonly number[]} One-based frame numbers in capture order.
 */
export function OfficialExampleFrames(kind) {
    return examples[kind].frames ?? officialCaptureFrames;
}

/**
 * @brief Register the original page, modules and assets with its deterministic capture hook.
 * @param {Map<string, object>} assets Path-to-response table used by the loopback reference server.
 * @param {string} root Three.js r187 source checkout.
 * @param {string} kind Key of the example selected by the caller.
 */
export async function AddOfficialExampleAssets(assets, root, kind) {
    const { name, sha256, prepare, ready, render, scale = "", assets: fixtureAssets = [],
        deterministicSource, addons = [] } = examples[kind];
    const path = `/examples/${name}.html`;
    const bytes = await readFile(join(root, "examples", name + ".html"));
    const hash = data => createHash("sha256").update(data).digest("hex");
    if (hash(bytes) !== sha256) throw new Error(`Expected the stock r187 page ${name}`);
    const original = bytes.toString("utf8");
    const source = deterministicSource ? deterministicSource(original) : original;
    const moduleEnd = source.lastIndexOf("</script>");
    if (moduleEnd < 0) throw new Error("The official example has no module script");
    // Keep the original renderer and animation code. Freeze its event loop and select
    // the previous pose explicitly so navigation speed cannot change the measured tick.
    const hook = `
        renderer?.setAnimationLoop(null);
        ${prepare}
        window.nxrOfficialExample = {
            revision: THREE.REVISION,
            ready: () => ${ready},
            render: frame => { ${render} },
            setScale: ratio => { renderer.setPixelRatio(ratio); ${scale} },
            get gl() { return renderer.getContext(); },
            get renderer() { return renderer; },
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
    for (const asset of fixtureAssets) {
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
 * @brief Move the reference's tone mapping after a linear HDR multisample resolve.
 * @param {import("playwright").Page} page Stock lamp page with its capture hook installed.
 * @return {Promise<void>} The original scene will be rendered and presented in two stages.
 * @details This diagnostic retains the scene and camera and changes the output order only.
 */
async function EnableLinearResolveDiagnostic(page) {
    await page.evaluate(async () => {
        const THREE = await import("/build/three.module.js");
        const example = window.nxrOfficialExample;
        const { renderer, render } = example;
        const size = renderer.getDrawingBufferSize(new THREE.Vector2());
        const target = new THREE.WebGLRenderTarget(size.x, size.y, {
            type: THREE.HalfFloatType,
            samples: 4,
            minFilter: THREE.NearestFilter,
            magFilter: THREE.NearestFilter,
        });
        const presentation = new THREE.Scene();
        const camera = new THREE.OrthographicCamera(-1, 1, 1, -1, 0, 10);
        camera.position.z = 1;
        const material = new THREE.MeshBasicMaterial({
            map: target.texture, depthTest: false, depthWrite: false,
        });
        presentation.add(new THREE.Mesh(new THREE.PlaneGeometry(2, 2), material));
        // Three.js uses the render target's working color space, then tone maps the
        // resolved texture when the presentation mesh writes to the WebGL canvas.
        example.render = frame => {
            renderer.setRenderTarget(target);
            render(frame);
            renderer.setRenderTarget(null);
            renderer.render(presentation, camera);
        };
    });
}

/**
 * @brief Capture a stock canvas or measure GPU completion for 100 frames.
 * @param {import("playwright").Page} page Playwright page sharing the reference server.
 * @param {string} kind Key of the example selected by the caller.
 * @param {boolean} benchmark Whether to time the frame sequence instead of copying the canvas.
 * @param {number} scale Physical pixel ratio used for the untimed spatial reference.
 * @return {Promise<object[]>} Zero captures for timing, or one RGB sheet of the requested poses.
 */
export async function ReferenceOfficialFrames(page, kind, benchmark, scale = 1) {
    const { name, samples = 4 } = examples[kind];
    const frames = OfficialExampleFrames(kind);
    await page.setViewportSize({ width: 640, height: 432 });
    await page.goto(new URL(`/examples/${name}.html`, page.url()).href);
    await page.waitForFunction(() => window.nxrOfficialExample?.ready());
    await page.evaluate(expectedSamples => {
        const { gl, renderer, revision } = window.nxrOfficialExample;
        // Some pages start their loop from async loader callbacks after the hook is installed.
        renderer.setAnimationLoop(null);
        if (revision !== "187" || gl.drawingBufferWidth !== 640 ||
            gl.drawingBufferHeight !== 432 || gl.getParameter(gl.SAMPLES) !== expectedSamples) {
            throw new Error(`Expected a 640×432 r187 buffer with ${expectedSamples} MSAA samples`);
        }
    }, samples);
    if (kind === "instancing-morph" && process.env.NXR_REFERENCE_MORPH_NO_SHADOWS === "1") {
        console.log("Diagnostic comparison with shadow maps disabled");
    }
    if (!benchmark && kind.startsWith("gltf-") && process.env.NXR_REFERENCE_LINEAR_RESOLVE === "1") {
        await EnableLinearResolveDiagnostic(page);
        console.log("Diagnostic comparison with tone mapping after linear HDR MSAA resolve");
    }
    if (benchmark) {
        const { frameP50, frameP95 } = await page.evaluate(async () => {
            const { ProfileCompletedFrames } = await import("/frame-completion.mjs");
            const { gl, render } = window.nxrOfficialExample;
            return ProfileCompletedFrames(gl, index => render(index + 1), 7, 100);
        });
        console.log(`Three.js r187 ${name} (640×432, ${samples || 1} sample(s))`);
        console.log(`Update to GPU completion p50 ${frameP50.toFixed(6)} ms, p95 `
            + `${frameP95.toFixed(6)} ms (100 frames)`);
        return [];
    }
    if (scale !== 1) {
        await page.evaluate(({ ratio, samples }) => {
            // Preserve CSS viewport, camera, assets and animation. Only spatial sampling changes.
            const { gl, setScale } = window.nxrOfficialExample;
            setScale(ratio);
            if (gl.drawingBufferWidth !== 640 * ratio || gl.drawingBufferHeight !== 432 * ratio ||
                gl.getParameter(gl.SAMPLES) !== samples) {
                throw new Error("Supersampled framebuffer size or MSAA count differs");
            }
        }, { ratio: scale, samples });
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
    }, frames);
    return [{ ...capture, pixels: Buffer.from(capture.pixels, "base64") }];
}
