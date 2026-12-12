/**
 * @file three-model-scenes.mjs
 * @brief Render material and animation fixtures with pinned Three.js model loaders.
 */

import * as THREE from "three";
import { GLTFLoader } from "three/addons/loaders/GLTFLoader.js";
import { DescribeSkin } from "./three-skin-state.mjs";

/**
 * @brief Read a top-down linear RGB image from the reference renderer.
 */
function CaptureFrame(renderer, target, scene, camera) {
    const { width, height } = target ?? renderer.domElement;
    const rgba = new Uint8Array(width * height * 4);
    const rgb = new Uint8Array(width * height * 3);
    renderer.render(scene, camera);
    if (target) {
        renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
    } else {
        const gl = renderer.getContext();
        gl.readPixels(0, 0, width, height, gl.RGBA, gl.UNSIGNED_BYTE, rgba);
    }
    if (renderer.getContext().getError() !== 0) {
        throw new Error("Reading the Three.js model failed");
    }
    for (let y = 0; y < height; ++y) {
        for (let x = 0; x < width; ++x) {
            const from = ((height - y - 1) * width + x) * 4;
            const to = (y * width + x) * 3;
            rgb[to] = rgba[from];
            rgb[to + 1] = rgba[from + 1];
            rgb[to + 2] = rgba[from + 2];
        }
    }

    // Keep the payload compact when Playwright transfers it into Node.
    const chunks = [];
    for (let i = 0; i < rgb.length; i += 16384) {
        chunks.push(String.fromCharCode(...rgb.subarray(i, i + 16384)));
    }
    return { width, height, base64: btoa(chunks.join("")), revision: THREE.REVISION };
}

/**
 * @brief Render a shared Cycles fixture through the original Three.js WebGL PBR path.
 * @param {boolean} measure Time completed frames before taking the comparison image.
 * @return Display-referred RGB at the exported camera, exposure and resolution.
 */
export async function CaptureMaterialLightRoom(measure = false) {
    const { RectAreaLightUniformsLib } = await import("three/addons/lights/RectAreaLightUniformsLib.js");
    const { scene, cameras, parser } = await new GLTFLoader().loadAsync("/model.glb");
    if (THREE.REVISION !== "187" || cameras.length !== 1) {
        throw new Error("Expected r187 and the camera shared with Cycles");
    }
    RectAreaLightUniformsLib.init();
    scene.background = new THREE.Color(0);
    const lightDefinitions = parser.json.extensions.KHR_lights_punctual.lights;
    const emitter = parser.json.nodes.find(node => {
        const index = node.extensions?.KHR_lights_punctual?.light;
        return lightDefinitions[index]?.name === "Reference rectangle 2x1 carrier";
    });
    let carrier;
    scene.traverse(node => {
        if (node.isMesh) {
            node.castShadow = true;
            node.receiveShadow = true;
        } else if (node.isSpotLight && node.userData.name === emitter?.name) {
            carrier = node;
        } else if (node.isLight && node.shadow) {
            node.castShadow = true;
            node.shadow.mapSize.set(1024, 1024);
            node.shadow.camera.far = 20;
            node.shadow.bias = -0.0003;
            node.shadow.normalBias = 0.003;
            node.shadow.radius = 3;
        }
    });
    if (emitter) {
        if (!carrier) throw new Error("The shared rectangle carrier was not imported");
        // Restore the 2×1 Lambertian emitter carried as a punctual glTF light.
        carrier.add(new THREE.RectAreaLight(carrier.color, 2 * carrier.intensity, 2, 1));
        carrier.intensity = 0;
    }
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    renderer.setSize(640, 400);
    renderer.shadowMap.enabled = true;
    renderer.shadowMap.type = THREE.PCFShadowMap;
    renderer.toneMapping = THREE.ACESFilmicToneMapping;
    renderer.toneMappingExposure = 1;
    const [camera] = cameras;
    camera.aspect = 640 / 400;
    camera.updateProjectionMatrix();
    try {
        /*
         * Match BenchmarkOfficialFrames and keep the comparison readback outside the samples.
         */
        let timing;
        if (measure) {
            const { ProfileCompletedFrames } = await import("/frame-completion.mjs");
            timing = await ProfileCompletedFrames(renderer.getContext(),
                () => renderer.render(scene, camera), 7, 100);
        }
        return [{ ...CaptureFrame(renderer, null, scene, camera), timing }];
    } finally {
        renderer.dispose();
    }
}

/**
 * @brief Use the stock WebP image loader on the same three cards as the native capture.
 * @return The linear RGB reference rendered by Three.js r187.
 */
export async function CaptureWebpTextures() {
    const { scene } = await new GLTFLoader().loadAsync("/model.glb");
    const blend = scene.getObjectByName("WebpBlend")?.material;
    const mask = scene.getObjectByName("WebpMask")?.material;
    const pbr = scene.getObjectByName("WebpPbr")?.material;
    const actual = [blend?.map?.image.width, mask?.map?.image.height,
        pbr?.map?.colorSpace, pbr?.metalnessMap?.colorSpace, pbr?.emissiveMap?.channel];
    const expected = [13, 9, THREE.SRGBColorSpace, THREE.NoColorSpace, 1];
    if (actual.some((value, i) => value !== expected[i])) {
        throw new Error("Three.js WebP dimensions or bindings differ: " + JSON.stringify(actual));
    }
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(144, 96);
    const camera = new THREE.OrthographicCamera(0, 144, 96, 0, 0.1, 16);
    camera.position.z = 4;
    const light = new THREE.DirectionalLight(0xffffff, 2);
    light.position.set(0.15, 0.3, 1.5);
    scene.add(light);
    renderer.setRenderTarget(target);
    renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
    try {
        return [CaptureFrame(renderer, target, scene, camera)];
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture two Bath Day poses with fixed direct lights and the original materials.
 * @return Two linear RGB images from Three.js r187 WebGLRenderer.
 */
export async function CaptureWebpBath() {
    const { DRACOLoader } = await import("three/addons/loaders/DRACOLoader.js");
    const decoder = new DRACOLoader().setDecoderPath("/addons/libs/draco/gltf/");
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(480, 360);
    try {
        const { scene, animations, parser } = await new GLTFLoader().setDRACOLoader(decoder).loadAsync("/model.glb");
        if (!parser.json.extensionsRequired.includes("EXT_texture_webp") ||
            !parser.json.extensionsRequired.includes("KHR_draco_mesh_compression") ||
            !animations[0]?.tracks.length) {
            throw new Error("Bath Day lost its authored WebP, Draco or animation data");
        }
        const camera = new THREE.PerspectiveCamera(60, 480 / 360, 0.1, 100);
        camera.position.set(-6, 5, 6);
        camera.lookAt(0, 2, 0);
        scene.add(new THREE.AmbientLight(0xffffff, 0.22));
        const light = new THREE.DirectionalLight(0xffffff, 2.1);
        light.position.set(-3, 7, 5);
        scene.add(light);
        const mixer = new THREE.AnimationMixer(scene);
        mixer.clipAction(animations[0]).play();
        renderer.setRenderTarget(target);
        renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
        return [0.125, 0.625].map(time => {
            mixer.setTime(time);
            return CaptureFrame(renderer, target, scene, camera);
        });
    } finally {
        target.dispose();
        renderer.dispose();
        decoder.dispose();
    }
}

/**
 * @brief Capture the original Forest House GLB with the browser's AVIF and Draco decoders.
 * @return Linear RGB rendered from the original example camera.
 */
export async function CaptureAvifForest() {
    const { DRACOLoader } = await import("three/addons/loaders/DRACOLoader.js");
    const decoder = new DRACOLoader().setDecoderPath("/addons/libs/draco/gltf/");
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(480, 360);
    try {
        const { scene, parser } = await new GLTFLoader().setDRACOLoader(decoder).loadAsync("/model.glb");
        const extensions = parser.json.extensionsRequired;
        if (!extensions.includes("EXT_texture_avif") || !extensions.includes("KHR_draco_mesh_compression")) {
            throw new Error("Forest House lost its original compressed textures or meshes");
        }
        const camera = new THREE.PerspectiveCamera(45, 480 / 360, 0.1, 100);
        camera.position.set(1.5, 4, 9);
        camera.lookAt(0, 2, 0);
        renderer.setRenderTarget(target);
        renderer.setClearColor(new THREE.Color().setRGB(245 / 255, 238 / 255, 220 / 255), 1);
        return [CaptureFrame(renderer, target, scene, camera)];
    } finally {
        target.dispose();
        renderer.dispose();
        decoder.dispose();
    }
}

/** @brief Create the same directional color ramp used for native horizon lighting. */
function MakeTangentHorizon() {
    const width = 256, height = 128;
    const pixels = new Float32Array(width * height * 4);
    for (let y = 0; y < height; ++y) {
        const vertical = Math.cos(Math.PI * (1 - (y + 0.5) / height));
        const sky = 0.5 + 0.5 * Math.tanh(10 * vertical);
        for (let x = 0; x < width; ++x) {
            const i = (y * width + x) * 4;
            pixels[i] = 0.12 + 0.43 * sky;
            pixels[i + 1] = 0.055 + 0.61 * sky;
            pixels[i + 2] = 0.034 + 0.81 * sky;
            pixels[i + 3] = 1;
        }
    }
    const texture = new THREE.DataTexture(pixels, width, height, THREE.RGBAFormat, THREE.FloatType);
    texture.colorSpace = THREE.LinearSRGBColorSpace;
    texture.mapping = THREE.EquirectangularReflectionMapping;
    texture.minFilter = texture.magFilter = THREE.LinearFilter;
    texture.needsUpdate = true;
    return texture;
}

/** @brief Capture the original Khronos normal chart on both faces. */
async function CaptureNormalTangentWithLighting(useEnvironment) {
    const { scene: root } = await new GLTFLoader().loadAsync("/model.glb");
    let mesh;
    root.traverse(object => { if (object.isMesh) mesh = object; });
    if (!mesh?.material.normalMap || !mesh.material.roughnessMap ||
        mesh.material.side !== THREE.DoubleSide) {
        throw new Error("The Khronos normal-tangent model lost its original PBR material");
    }
    // GLTFLoader returns a Group. WebGLRenderer only binds an environment from a Scene.
    const scene = new THREE.Scene();
    scene.add(root);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(560, 448);
    renderer.setRenderTarget(target);
    renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
    const camera = new THREE.OrthographicCamera(-1.6, 1.6, 1.28, -1.28, 0.1, 16);
    const key = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.82, 0.61), 1.5);
    const fill = new THREE.DirectionalLight(new THREE.Color().setRGB(0.55, 0.77, 1), 0.9);
    const environment = useEnvironment ? MakeTangentHorizon() : null;
    if (environment) {
        scene.environment = environment;
    } else {
        scene.add(key, fill);
    }
    try {
        return [1, -1].map(sign => {
            camera.position.set(0, -0.06, 4 * sign);
            camera.lookAt(0, -0.06, 0);
            key.position.set(0.65, 1.2, 2.2 * sign);
            fill.position.set(-0.9, -0.5, 1.8 * sign);
            return CaptureFrame(renderer, target, scene, camera);
        });
    } finally {
        environment?.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Render the Khronos normal chart with the two matched directional lights. */
export async function CaptureNormalTangent() {
    return CaptureNormalTangentWithLighting(false);
}

/** @brief Render a colored horizon reflected by the Khronos normal chart. */
export async function CaptureNormalTangentIbl() {
    return CaptureNormalTangentWithLighting(true);
}

/** @brief Render the glTF placements and one independent edit with stock r187 instances. */
export async function CaptureGltfInstancing() {
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const repeated = gltf.scene.getObjectByName("Repeated");
    const sparse = gltf.scene.getObjectByName("Sparse");
    const repeatedMeshes = repeated.children.filter(child => child.isInstancedMesh);
    const sparseMeshes = sparse.children.filter(child => child.isInstancedMesh);
    if (repeatedMeshes.length !== 2 || sparseMeshes.length !== 2 ||
        repeatedMeshes[0].count !== 4 || sparseMeshes[0].count !== 2 ||
        repeatedMeshes[0].geometry.getAttribute("_ID").getX(0) !== 411 ||
        sparseMeshes[0].geometry.getAttribute("_ID").getX(0) !== 521 ||
        gltf.scene.getObjectByName("OrdinaryChild").isInstancedMesh) {
        throw new Error("Expected independent authored placements and the ordinary child in r187");
    }
    const camera = new THREE.OrthographicCamera(-4.8, 4.8, 3.2, -3.2, 0.1, 16);
    camera.position.set(0, 0, 5);
    camera.lookAt(0, 0, 0);
    const scene = new THREE.Scene();
    const key = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.9, 0.79), 2.2);
    key.position.set(0.3, 1.6, 3.0);
    scene.add(gltf.scene, key);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(192, 128);
    renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
    renderer.setRenderTarget(target);
    try {
        const loaded = CaptureFrame(renderer, target, scene, camera);
        const piece = repeatedMeshes[0];
        const matrix = new THREE.Matrix4();
        piece.getMatrixAt(0, matrix);
        matrix.elements[12] += 0.17;
        matrix.elements[13] += 1.15;
        piece.setMatrixAt(0, matrix);
        // Write through the imported normalized integer attribute's component conversion.
        piece.instanceColor.setXYZ(0, 61 / 255, 194 / 255, 1);
        piece.count = 2;
        piece.instanceMatrix.needsUpdate = true;
        piece.instanceColor.needsUpdate = true;
        piece.computeBoundingSphere();
        return [loaded, CaptureFrame(renderer, target, scene, camera)];
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture the four material states using r187's primitive material adaptation.
 */
export async function CaptureGltfMaterialVariants() {
    const extension = "KHR_materials_variants";
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const variants = gltf.userData.gltfExtensions[extension].variants;
    if (variants.map(variant => variant.name).join("|") !== "Glaze 🐉|Ink|Archive") {
        throw new Error("Unexpected material variant names in the pinned fixture");
    }

    const bindings = [];
    gltf.scene.traverse(object => {
        const mappings = object.userData.gltfExtensions?.[extension]?.mappings;
        if (mappings) bindings.push({ object, mappings, original: object.material });
    });
    if (bindings.length !== 6) {
        throw new Error("Reference did not load all repeated material variant primitives");
    }

    const camera = new THREE.OrthographicCamera(-2, 2, 1.25, -1.25, 0.1, 16);
    camera.position.z = 4;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(192, 120);
    renderer.setClearColor(new THREE.Color(16 / 255, 24 / 255, 32 / 255), 1);
    renderer.setRenderTarget(target);
    try {
        const frames = [CaptureFrame(renderer, target, gltf.scene, camera)];
        for (let index = 0; index < variants.length; ++index) {
            // Follow the r187 variants example. Assign the glTF material first, then let
            // the parser adapt it to the primitive's geometry and drawable kind.
            await Promise.all(bindings.map(async ({ object, mappings, original }) => {
                const entry = mappings.find(mapping => mapping.variants.includes(index));
                object.material = entry ? await gltf.parser.getDependency("material", entry.material)
                    : original;
                if (entry) gltf.parser.assignFinalMaterial(object);
            }));
            frames.push(CaptureFrame(renderer, target, gltf.scene, camera));
        }
        return frames;
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render the same joint and Morph target under Three.js weighted actions and crossfade.
 * @param {boolean} additive Capture the isolated additive-layer sequence when true.
 */
async function CaptureAnimationLayers(additive) {
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const mesh = gltf.scene.getObjectByName("Deformed");
    if (!mesh?.isSkinnedMesh || mesh.morphTargetInfluences?.length !== 1) {
        throw new Error("Animation blend fixture did not load a skinned and morphed mesh");
    }
    const camera = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.1, 16);
    camera.position.z = 4;
    // Match the native subpixel camera offset used to avoid a raster rule tie at 90 degrees.
    if (additive) camera.position.y = 1 / 256;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(192, 144);
    renderer.setClearColor(new THREE.Color(16 / 255, 24 / 255, 32 / 255), 1);
    renderer.setRenderTarget(target);
    const mixer = new THREE.AnimationMixer(gltf.scene);
    const idle = mixer.clipAction(gltf.animations[0]);
    const reach = mixer.clipAction(gltf.animations[1]);
    const capture = () => CaptureFrame(renderer, target, gltf.scene, camera);
    try {
        if (additive) {
            const layer = THREE.AnimationUtils.makeClipAdditive(gltf.animations[1].clone());
            const overlay = mixer.clipAction(layer).setEffectiveWeight(0.5);
            idle.setEffectiveWeight(0.5).play();
            overlay.play();
            mixer.setTime(0.5);
            if (Math.abs(mesh.morphTargetInfluences[0] - 0.15625) > 1e-6) {
                throw new Error("Reference additive Morph pose did not retain the base weight");
            }
            const weighted = capture();
            overlay.setEffectiveWeight(1.5);
            mixer.setTime(1);
            const extrapolated = capture();
            idle.stop();
            mixer.update(0);
            const solo = capture();
            overlay.stop();
            mixer.update(0);
            return [weighted, extrapolated, solo, capture()];
        }
        idle.play();
        mixer.setTime(0.5);
        const single = capture();

        // The unfilled half of the total weight uses the authored pose.
        idle.setEffectiveWeight(0.25);
        reach.setEffectiveWeight(0.25).play();
        mixer.setTime(0.5);
        if (Math.abs(mesh.morphTargetInfluences[0] - 0.390625) > 1e-6) {
            throw new Error("Reference weighted Morph pose did not include the rest influence");
        }
        const weighted = capture();

        // Start the second clip half a second into Idle before scheduling the fade.
        mixer.stopAllAction();
        idle.reset().setEffectiveWeight(1).play();
        mixer.setTime(0.5);
        reach.reset().setEffectiveWeight(1).play();
        idle.crossFadeTo(reach, 1, false);
        mixer.update(0.5);
        if (Math.abs(mesh.morphTargetInfluences[0] - 0.59375) > 1e-6) {
            throw new Error("Reference crossfade did not use separate clip-local clocks");
        }
        const midpoint = capture();
        mixer.update(0.5);
        return [single, weighted, midpoint, capture()];
    } finally {
        mixer.stopAllAction();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Capture the four absolute and crossfaded poses of the animated glTF. */
export async function CaptureAnimationBlend() {
    return CaptureAnimationLayers(false);
}

/** @brief Capture the four additive poses of the pinned animated glTF. */
export async function CaptureAnimationAdditive() {
    return CaptureAnimationLayers(true);
}

/** @brief Compare the stock r187 RGBA8 fallback and its authored mip sampling. */
export async function CaptureBasisTextures() {
    const { KTX2Loader } = await import("three/addons/loaders/KTX2Loader.js");
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(192, 128);
    // Ask the stock transcoder to select its RGBA8 fallback so the reference storage matches NXR.
    const basis = new KTX2Loader().setTranscoderPath("/addons/libs/basis/")
        .detectSupport({ extensions: { has: () => false } });
    try {
        const gltf = await new GLTFLoader().setKTX2Loader(basis).loadAsync("/model.glb");
        gltf.scene.traverse(object => {
            if (object.isMesh && object.material.map?.mipmaps?.length !== 6) {
                throw new Error("Three.js did not select the Basis extension's authored mip chain");
            }
        });
        const camera = new THREE.OrthographicCamera(0, 192, 128, 0, 0.1, 16);
        camera.position.set(0, 0, 4);
        camera.lookAt(0, 0, 0);
        renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
        renderer.setRenderTarget(target);
        return [CaptureFrame(renderer, target, gltf.scene, camera)];
    } finally {
        basis.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Render the pinned Wavefront asset with stock r187 OBJ and MTL loaders. */
export async function CaptureObj(kind) {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const cards = kind === "cards";
    const bareCloud = kind === "cloud";
    const primitives = kind === "primitives" || bareCloud;
    const [{ OBJLoader }, { MTLLoader }, obj, mtl] = await Promise.all([
        import("three/addons/loaders/OBJLoader.js"),
        import("three/addons/loaders/MTLLoader.js"),
        fetch("/obj-source/model.obj").then(response => response.text()),
        bareCloud ? null : fetch("/obj-source/materials.mtl").then(response => response.text()),
    ]);
    const manager = new THREE.LoadingManager();
    const loader = new OBJLoader();
    if (mtl !== null) {
        const loaded = new Promise((resolve, reject) => {
            manager.onLoad = resolve;
            manager.onError = path => reject(new Error("Could not load OBJ texture " + path));
        });
        const materials = new MTLLoader(manager).parse(mtl, "/obj-source/");
        materials.preload();
        loader.setMaterials(materials);
        await loaded;
    }
    const model = loader.parse(obj);
    const camera = primitives ? new THREE.OrthographicCamera(0, 128, 96, 0, 0.1, 16) :
        cards ? new THREE.OrthographicCamera(-3, 3, 2, -2, 0.1, 16) :
        new THREE.OrthographicCamera(-1.15, 1.15, 1.15, -1.15, 0.1, 16);
    if (primitives) {
        camera.position.set(0, 0, 4);
    } else if (cards) {
        camera.position.set(0, 0, 6);
    } else {
        const bounds = new THREE.Box3().setFromObject(model, true);
        const extent = bounds.getSize(new THREE.Vector3());
        const scale = 1.8 / Math.max(extent.x, extent.y, extent.z);
        model.scale.setScalar(scale);
        model.position.copy(bounds.getCenter(new THREE.Vector3())).multiplyScalar(-scale);
        camera.position.set(1.25, 0.4, 3.2);
    }
    camera.lookAt(0, 0, 0);
    const scene = new THREE.Scene();
    scene.add(model, new THREE.AmbientLight(0xffffff, 1.45));
    const key = new THREE.DirectionalLight(0xffffff, 0.7);
    key.position.set(0.4, 0.6, 2);
    if (!primitives) scene.add(key);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const size = primitives ? [128, 96] : cards ? [288, 192] : [384, 384];
    const clear = primitives ? [0.035, 0.055, 0.085] : [0.06, 0.1, 0.14];
    const target = new THREE.WebGLRenderTarget(...size);
    renderer.setClearColor(new THREE.Color().setRGB(...clear), 1);
    renderer.toneMapping = THREE.NoToneMapping;
    renderer.setRenderTarget(target);
    let triangles = 0;
    let segments = 0;
    let points = 0;
    model.traverse(object => {
        const count = object.geometry?.attributes.position?.count;
        if (object.isMesh) triangles += count / 3;
        if (object.isLineSegments) segments += count / 2;
        if (object.isPoints) points += count;
    });
    const expected = primitives ? (bareCloud ? [0, 0, 4] : [2, 5, 4]) : [cards ? 12 : 5004, 0, 0];
    if ([triangles, segments, points].some((count, i) => count !== expected[i])) {
        throw new Error(`Unexpected topology in pinned OBJ reference: ${triangles} faces, ${segments} segments, ${points} points`);
    }
    try {
        return CaptureFrame(renderer, target, scene, camera);
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Capture the Three.js binary FBX at three weights with a fixed undeformed framing. */
export async function CaptureFbxBlendShape() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { FBXLoader } = await import("three/addons/loaders/FBXLoader.js");
    const model = new FBXLoader().parse(await (await fetch("/model.glb")).arrayBuffer(), "/");
    const center = new THREE.Box3().setFromObject(model, true).getCenter(new THREE.Vector3());
    const meshes = [];
    const material = new THREE.MeshBasicMaterial({ color: new THREE.Color().setRGB(0.87, 0.56, 0.21) });
    model.traverse(object => {
        if (object.isMesh) {
            meshes.push(object);
            object.material = material;
        }
    });
    if (meshes.length !== 1 || meshes[0].morphTargetDictionary?.["Key 1"] !== 0) {
        throw new Error("Expected exactly one named FBX morph target from the pinned fixture");
    }

    const scene = new THREE.Scene();
    scene.add(model);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(384, 320);
    const camera = new THREE.PerspectiveCamera(37, target.width / target.height, 1, 1000);
    camera.position.copy(center).add(new THREE.Vector3(40, 100, 500));
    camera.lookAt(center);
    renderer.setClearColor(new THREE.Color().setRGB(0.038, 0.063, 0.11), 1);
    renderer.setRenderTarget(target);
    try {
        return [0, 0.5, 1].map(weight => {
            meshes[0].morphTargetInfluences[0] = weight;
            return CaptureFrame(renderer, target, scene, camera);
        });
    } finally {
        material.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Capture the published Samba FBX clip at the native test's three sample times. */
export async function CaptureFbxAnimation() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { FBXLoader } = await import("three/addons/loaders/FBXLoader.js");
    const model = new FBXLoader().parse(await (await fetch("/model.glb")).arrayBuffer(), "/");
    const clip = model.animations.find(clip => clip.name === "mixamo.com");
    const material = new THREE.MeshBasicMaterial({ color: new THREE.Color().setRGB(0.76, 0.53, 0.28) });
    let joints = 0;
    model.traverse(object => {
        if (object.isMesh) object.material = material;
        if (object.isSkinnedMesh) joints = Math.max(joints, object.skeleton.bones.length);
    });
    if (!clip || clip.duration <= 2.1 || joints < 50) {
        throw new Error("The Samba FBX clip or joint palette is missing");
    }

    const mixer = new THREE.AnimationMixer(model);
    mixer.clipAction(clip).play();
    const scene = new THREE.Scene();
    scene.add(model);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(480, 480);
    const camera = new THREE.PerspectiveCamera(48, 1, 1, 1000);
    camera.position.set(110, 142, 350);
    camera.lookAt(0, 91, 0);
    renderer.setClearColor(new THREE.Color().setRGB(0.035, 0.055, 0.08), 1);
    renderer.setRenderTarget(target);
    try {
        return [0.45, 1.25, 2.1].map(time => {
            mixer.setTime(time);
            return CaptureFrame(renderer, target, scene, camera);
        });
    } finally {
        material.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Generate the same three-panel HDR studio radiance as the C++ Environment::Studio. */
export function BuildStudioPanorama() {
    const width = 256;
    const height = 128;
    const pixels = new Float32Array(width * height * 4);
    const ray = new THREE.Vector3();
    const panels = [
        [new THREE.Vector3(0.45, 0.65, 0.65).normalize(), 13, [6.5, 5.8, 4.6]],
        [new THREE.Vector3(-0.65, 0.3, 0.72).normalize(), 9, [1.9, 2.6, 3.5]],
        [new THREE.Vector3(-0.2, 0.65, -0.8).normalize(), 16, [3.5, 4.1, 5.0]],
    ];
    for (let y = 0; y < height; ++y) {
        const latitude = Math.PI * ((y + 0.5) / height - 0.5);
        for (let x = 0; x < width; ++x) {
            const longitude = 2 * Math.PI * ((x + 0.5) / width - 0.5);
            ray.set(Math.cos(latitude) * Math.cos(longitude), Math.sin(latitude),
                Math.cos(latitude) * Math.sin(longitude));
            const index = (y * width + x) * 4;
            for (const [channel, base] of [0.32, 0.35, 0.40].entries()) {
                let value = base * (0.72 + 0.28 * ray.y);
                for (const [direction, concentration, tint] of panels) {
                    value += tint[channel] * Math.exp(concentration * (direction.dot(ray) - 1));
                }
                pixels[index + channel] = value;
            }
            pixels[index + 3] = 1;
        }
    }
    const texture = new THREE.DataTexture(pixels, width, height, THREE.RGBAFormat, THREE.FloatType);
    texture.colorSpace = THREE.LinearSRGBColorSpace;
    texture.mapping = THREE.EquirectangularReflectionMapping;
    texture.magFilter = THREE.LinearFilter;
    texture.minFilter = THREE.LinearFilter;
    texture.needsUpdate = true;
    return texture;
}

/** @brief Render the pinned glTF clearcoat fixture with isolated direct and environment light. */
export async function CaptureClearcoat() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const mapped = gltf.scene.getObjectByName("MappedCoat")?.material;
    if (!mapped?.isMeshPhysicalMaterial || mapped.clearcoat !== 0.85 ||
        mapped.clearcoatRoughness !== 0.32 || !mapped.clearcoatMap ||
        !mapped.clearcoatRoughnessMap || !mapped.clearcoatNormalMap) {
        throw new Error("The clearcoat fixture is missing its authored layers");
    }

    const light = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.82, 0.68), 2.8);
    light.position.set(0.2, 0.25, 3);
    return CaptureLitFixture(gltf.scene, 360, light);
}

/** @brief Capture the brushed glTF surfaces under directional light and studio IBL. */
export async function CaptureAnisotropy() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const mapped = gltf.scene.getObjectByName("MappedBrush")?.material;
    if (!mapped?.isMeshPhysicalMaterial || mapped.anisotropy !== 0.82 ||
        mapped.anisotropyRotation !== 0.35 || mapped.anisotropyMap?.channel !== 1 ||
        !mapped.clearcoatNormalMap) {
        throw new Error("The anisotropy fixture is missing its authored brush or clearcoat data");
    }
    const light = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.86, 0.72), 2.1);
    light.position.set(0.4, 0.25, 3);
    return CaptureLitFixture(gltf.scene, 480, light);
}

/** @brief Capture glTF films under directional light and studio IBL in the same camera. */
export async function CaptureIridescence() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const mapped = gltf.scene.getObjectByName("IndependentFilmMaps")?.material;
    if (!mapped?.isMeshPhysicalMaterial || mapped.iridescence !== 0.94 ||
        mapped.iridescenceIOR !== 1.35 || mapped.iridescenceMap?.channel !== 1 ||
        mapped.iridescenceThicknessMap?.channel !== 2 || !mapped.anisotropyMap ||
        !mapped.clearcoatNormalMap) {
        throw new Error("The film fixture is missing its authored maps or layers");
    }
    const sun = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.91, 0.82), 2.4);
    sun.position.set(0.35, 0.24, 3);
    return CaptureLitFixture(gltf.scene, 480, sun);
}

/** @brief Capture the pinned folded fabric under a grazing light and studio IBL. */
export async function CaptureSheen() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const layered = gltf.scene.getObjectByName("LayeredVelvet")?.material;
    if (!layered?.isMeshPhysicalMaterial || layered.sheen !== 1 || layered.sheenRoughness !== 0.75 ||
        layered.sheenColorMap?.channel !== 1 || layered.sheenRoughnessMap?.channel !== 2 ||
        !layered.anisotropyMap || !layered.iridescenceMap || !layered.clearcoatMap) {
        throw new Error("The fabric fixture lost its sheen maps or material layers");
    }
    const light = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.88, 0.78), 2.6);
    light.position.set(0.18, 2.5, 1.1);
    return CaptureLitFixture(gltf.scene, 480, light);
}

/**
 * @brief Render the stock rough diffuse and height-map material extensions.
 * @return Directional and studio IBL captures of the same six glTF surfaces.
 */
export async function CaptureRoughDiffuse() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { scene } = await new GLTFLoader().loadAsync("/model.glb");
    const height = scene.getObjectByName("Height")?.material;
    const combined = scene.getObjectByName("Combined")?.material;
    const atlas = scene.getObjectByName("CombinedAtlas")?.material;
    if (!combined?.isMeshPhysicalMaterial || combined.diffuseRoughness !== 0.94 ||
        combined.diffuseRoughnessMap?.channel !== 2 || combined.bumpMap?.channel !== 1 ||
        combined.bumpScale !== 2.4 || height?.bumpScale !== 1 ||
        !atlas?.sheenColorMap || !atlas?.diffuseRoughnessMap) {
        throw new Error("The reference lost authored rough diffuse, height or layered maps");
    }
    const light = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.88, 0.78), 2.6);
    light.position.set(2.2, 0.65, 1.4);
    return CaptureLitFixture(scene, 480, light);
}

/** @brief Capture the same volume and backdrop at authored dispersion and at zero dispersion. */
export async function CaptureDispersion() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const split = gltf.scene.getObjectByName("SplitGlass")?.material;
    const layered = gltf.scene.getObjectByName("LayeredSpectrum")?.material;
    if (!split?.isMeshPhysicalMaterial || split.dispersion !== 5.5 || split.ior !== 1.42 ||
        layered?.dispersion !== 4 || layered.thicknessMap?.channel !== 1) {
        throw new Error("The dispersion fixture lost its authored indices, thickness or maps");
    }
    const scene = new THREE.Scene();
    scene.add(gltf.scene);
    scene.environment = BuildStudioPanorama();
    const camera = new THREE.PerspectiveCamera(28.072486, 2, 0.1, 20);
    camera.position.z = 8;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(480, 240);
    renderer.setClearColor(new THREE.Color().setRGB(0.025, 0.025, 0.025), 1);
    renderer.setRenderTarget(target);
    try {
        const authored = CaptureFrame(renderer, target, scene, camera);
        gltf.scene.traverse(object => {
            if (object.material?.isMeshPhysicalMaterial) {
                object.material.dispersion = 0;
            }
        });
        return [authored, CaptureFrame(renderer, target, scene, camera)];
    } finally {
        scene.environment.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Use a fixed two-unit viewing height above and below the physical material swatches.
 * @param root Imported glTF scene with the material swatches.
 * @param width Capture width at 60 pixels per world unit.
 * @param light Punctual source for the first capture. Studio IBL lights the second capture.
 * @return Matching linear directional and studio frames in that order.
 */
function CaptureLitFixture(root, width, light) {
    const scene = new THREE.Scene();
    const halfWidth = width / 120;
    const camera = new THREE.OrthographicCamera(-halfWidth, halfWidth, 2, -2, 0.1, 20);
    camera.position.z = 4;
    scene.add(root, light);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(width, 240);
    renderer.setClearColor(new THREE.Color().setRGB(0.025, 0.025, 0.025), 1);
    renderer.setRenderTarget(target);
    try {
        const direct = CaptureFrame(renderer, target, scene, camera);
        scene.remove(light);
        scene.environment = BuildStudioPanorama();
        return [direct, CaptureFrame(renderer, target, scene, camera)];
    } finally {
        scene.environment?.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture independent glTF UV bindings at authored and half opacity.
 * @param {boolean} khronos Use the standard rotation matrix in the reference.
 * @return Frames matching the native linear readback test in pose order.
 */
export async function CaptureGltfOpacity(khronos) {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const byName = (name) => gltf.scene.children.find((node) => node.userData.name === name)?.material;
    const unlit = byName("Unlit Alpha");
    const lit = byName("Lit Alpha");
    const primary = byName("Primary UV");
    if (!unlit?.isMeshBasicMaterial || !lit?.isMeshStandardMaterial || !primary?.isMeshBasicMaterial ||
        unlit.map?.channel !== 1 || lit.map?.channel !== 3 || lit.emissiveMap?.channel !== 2 ||
        primary.map?.channel !== 0 || !unlit.transparent || !lit.transparent || !primary.transparent) {
        throw new Error("The glTF opacity fixture is missing its authored UV sets or blend mode");
    }
    if (khronos) {
        // The direct r187 capture uses the loader's own matrix. For the spec capture,
        // substitute the standard rotation, retaining the imported scale and offset.
        const { matrix, offset, repeat, rotation } = unlit.map;
        const cosine = Math.cos(rotation);
        const sine = Math.sin(rotation);
        matrix.set(
            cosine * repeat.x, -sine * repeat.y, offset.x,
            sine * repeat.x, cosine * repeat.y, offset.y,
            0, 0, 1,
        );
        unlit.map.matrixAutoUpdate = false;
    }

    const camera = new THREE.OrthographicCamera(-1.5, 1.5, 0.75, -0.75, 0.1, 20);
    camera.position.z = 4;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    const target = new THREE.WebGLRenderTarget(192, 96);
    renderer.setClearColor(0, 0);
    renderer.setRenderTarget(target);
    try {
        const authored = CaptureFrame(renderer, target, gltf.scene, camera);
        // Three.js exposes opacity per material. Multiply each factor once to match the NXR root.
        for (const material of [unlit, lit, primary]) {
            material.opacity *= 0.5;
        }
        return [authored, CaptureFrame(renderer, target, gltf.scene, camera)];
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render the unlit alpha-mode and sidedness fixture against transparent black.
 * @return One linear RGB reference frame.
 */
export async function CaptureUnlitAlpha() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const byName = (name) => gltf.scene.getObjectByName(name)?.material;
    const masked = byName("AlphaMask");
    if (!masked?.isMeshBasicMaterial || masked.alphaTest !== 0.5 || masked.map?.channel !== 1 ||
        !byName("AlphaBlend")?.transparent || byName("AlphaOpaque")?.transparent ||
        byName("BackSingleSided")?.side !== THREE.FrontSide ||
        byName("BackDoubleSided")?.side !== THREE.DoubleSide) {
        throw new Error("The unlit fixture lost its authored coverage or face rules");
    }

    const camera = new THREE.OrthographicCamera(-1.5, 1.5, 1, -1, 0.1, 20);
    camera.position.z = 4;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    const target = new THREE.WebGLRenderTarget(192, 128);
    renderer.setClearColor(0, 0);
    renderer.setRenderTarget(target);
    try {
        return [CaptureFrame(renderer, target, gltf.scene, camera)];
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render glTF RGB and RGBA vertex colors in the rest and deformed poses.
 * @return Linear RGB frames with the same camera and light as the native run.
 */
export async function CaptureVertexColors() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const { scene, animations } = gltf;
    const rgb = scene.getObjectByName("NormalizedRGB");
    const mask = scene.getObjectByName("SparseMask");
    const deformed = scene.getObjectByName("AnimatedLit");
    const opaque = scene.getObjectByName("LitOpaque");
    const clip = animations.find((value) => value.name === "VertexColorMotion");
    if (rgb?.geometry.getAttribute("color")?.itemSize !== 3 ||
        mask?.geometry.getAttribute("color")?.itemSize !== 4 ||
        !deformed?.isSkinnedMesh || !deformed.morphTargetInfluences?.length || !clip ||
        opaque?.material.emissiveIntensity !== 3.5 || !opaque.material.emissiveMap) {
        throw new Error("The vertex color fixture lost a color, skin or morph stream");
    }

    const light = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.9, 0.78), 2.4);
    light.position.set(0.2, 2, 4);
    scene.add(light);
    const camera = new THREE.OrthographicCamera(-1.5, 1.5, 1, -1, 0.1, 20);
    camera.position.z = 4;
    const mixer = new THREE.AnimationMixer(scene);
    mixer.clipAction(clip).play();
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    const target = new THREE.WebGLRenderTarget(192, 128);
    renderer.setClearColor(0, 0);
    renderer.setRenderTarget(target);
    try {
        return [0, 0.6].map((time) => {
            mixer.setTime(time);
            return CaptureFrame(renderer, target, scene, camera);
        });
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Compare actual GLTFLoader point materials at their authored size and animated as sprites.
 */
export async function CaptureGltfPoints() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { scene, animations } = await new GLTFLoader().loadAsync("/model.glb");
    const indexed = scene.getObjectByName("Indexed");
    const shared = scene.getObjectByName("Shared");
    const opaque = scene.getObjectByName("Opaque");
    const blend = scene.getObjectByName("Blend");
    const clip = animations.find(({ name }) => name === "PointTranslation");
    const points = [indexed, shared, opaque, blend];
    if (!points.every(cloud => cloud?.isPoints && cloud.material.size === 1 &&
        cloud.material.sizeAttenuation === false) || !clip || indexed.geometry !== shared.geometry ||
        !indexed.geometry.getAttribute("uv") || indexed.material.alphaTest !== 0.5 ||
        !blend.material.transparent || blend.material.depthWrite || opaque.material.transparent ||
        Array.from(blend.geometry.index.array).join(",") !== "0,1,2") {
        throw new Error("The fixture lost point geometry, coverage or animation");
    }

    const camera = new THREE.OrthographicCamera(-1.5, 1.5, 1.125, -1.125, 0.1, 20);
    camera.position.z = 4;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(96, 72);
    const mixer = new THREE.AnimationMixer(scene);
    mixer.clipAction(clip).play();
    renderer.setRenderTarget(target);
    renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
    try {
        const rest = CaptureFrame(renderer, target, scene, camera);
        mixer.setTime(0.75);
        for (const cloud of points) {
            cloud.material.size = 9;
        }
        return [rest, CaptureFrame(renderer, target, scene, camera)];
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Exercise Three.js GLTFLoader's shared point and triangle morph clip at two raster sizes.
 */
export async function CaptureGltfPointMorph() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { scene, animations } = await new GLTFLoader().loadAsync("/model.glb");
    const indexed = scene.getObjectByName("Indexed");
    const shared = scene.getObjectByName("Shared");
    const clip = animations.find(({ name }) => name === "PointMorph");
    const geometry = indexed?.children[0]?.geometry;
    if (!geometry?.index || !clip || geometry !== shared?.children[0]?.geometry ||
        geometry.morphAttributes.position?.length !== 2 ||
        geometry.morphAttributes.color?.length !== 2 ||
        indexed.children[0].morphTargetDictionary?.Rise !== 1 ||
        !indexed.children[1].isPoints || !indexed.children[2].isMesh) {
        throw new Error("The mixed glTF reference lost a point or triangle morph target");
    }
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(96, 72);
    const camera = new THREE.OrthographicCamera(-1.5, 1.5, 1.125, -1.125, 0.1, 20);
    camera.position.z = 4;
    const mixer = new THREE.AnimationMixer(scene);
    mixer.clipAction(clip).play();
    renderer.setRenderTarget(target);
    renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
    try {
        // Compare evaluated keyframes. The native importer checks glTF node overrides separately.
        mixer.setTime(0);
        const rest = CaptureFrame(renderer, target, scene, camera);
        mixer.setTime(0.5);
        const unit = CaptureFrame(renderer, target, scene, camera);
        if (indexed.children.some(child => child.morphTargetInfluences[0] !== 0.5) ||
            shared.children.some(child => child.morphTargetInfluences[0] !== 0.25)) {
            throw new Error("The Three.js clip did not isolate the animated glTF instance");
        }
        scene.traverse(object => {
            if (object.isPoints) {
                object.material.size = 9;
            }
        });
        return [rest, unit, CaptureFrame(renderer, target, scene, camera)];
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture GLTFLoader's indexed and implicit triangle strips and fans.
 */
export async function CaptureGltfTriangleModes() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { scene, animations } = await new GLTFLoader().loadAsync("/model.glb");
    const implicitStrip = scene.getObjectByName("ImplicitStrip");
    const sparseStrip = scene.getObjectByName("SparseStrip");
    const implicitFan = scene.getObjectByName("ImplicitFan");
    const skinnedFan = scene.getObjectByName("SkinnedFan");
    const clip = animations.find(({ name }) => name === "FanMotion");
    const expected = [
        [implicitStrip, "0,1,2,3,2,1,2,3,4,5,4,3"],
        [sparseStrip, "3,6,1,5,1,6,1,5,5,2,5,5,5,2,2,2,2,2,2,2,7,4,7,2,7,4,0"],
        [implicitFan, "0,1,2,0,2,3,0,3,4,0,4,5,0,5,6"],
        [skinnedFan, "5,2,6,5,6,1,5,1,4,5,4,3,5,3,0,5,0,2"],
    ];
    if (expected.some(([mesh, order]) => !mesh?.isMesh ||
        Array.from(mesh.geometry.index?.array ?? []).join(",") !== order) ||
        !skinnedFan.isSkinnedMesh || skinnedFan.morphTargetDictionary?.Lift !== 0 ||
        !implicitStrip.geometry.getAttribute("uv1") || implicitStrip.material.map.channel !== 1 ||
        !clip) {
        throw new Error("The reference topology asset lost winding, UVs, skin or morph data");
    }
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(128, 96);
    const camera = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.1, 20);
    camera.position.z = 4;
    const mixer = new THREE.AnimationMixer(scene);
    mixer.clipAction(clip).play();
    renderer.setRenderTarget(target);
    renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
    try {
        mixer.setTime(0);
        const rest = CaptureFrame(renderer, target, scene, camera);
        mixer.setTime(0.5);
        const posed = CaptureFrame(renderer, target, scene, camera);
        camera.position.z = -4;
        camera.lookAt(0, 0, 0);
        return [rest, posed, CaptureFrame(renderer, target, scene, camera)];
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture the three glTF line modes and the animated strip with Three.js WebGL.
 * @param {boolean} khronos Supply the mask uniform omitted by r187's line material refresh.
 */
export async function CaptureGltfLines(khronos) {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { scene, animations } = await new GLTFLoader().loadAsync("/model.glb");
    const segments = scene.getObjectByName("Segments");
    const strip = scene.getObjectByName("Stroke");
    const loop = scene.getObjectByName("Loop");
    const clip = animations.find(({ name }) => name === "LineMorph");
    if (!segments?.isLineSegments || segments.geometry.index ||
        segments.material.map?.channel !== 1 || segments.material.alphaTest !== 0.5 ||
        !strip?.isLine || strip.isLineLoop || strip.isLineSegments ||
        [...strip.geometry.index.array].join(",") !== "2,0,3,1" ||
        strip.morphTargetDictionary?.Lower !== 0 || strip.material.depthWrite ||
        !loop?.isLineLoop || loop.geometry.index || !clip) {
        throw new Error("The Three.js reference did not load the expected line modes and materials");
    }
    if (khronos) {
        // LineBasicMaterial uses the stock basic shader. r187 loads the cutoff but does
        // not transfer it to this shader, so supply the same authored value before linking.
        segments.material.onBeforeCompile = shader => {
            shader.uniforms.alphaTest.value = segments.material.alphaTest;
        };
    }
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(96, 72);
    const camera = new THREE.OrthographicCamera(-1.5, 1.5, 1.125, -1.125, 0.1, 20);
    camera.position.z = 4;
    const mixer = new THREE.AnimationMixer(scene);
    mixer.clipAction(clip).play();
    renderer.setRenderTarget(target);
    renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
    try {
        mixer.setTime(0);
        const rest = CaptureFrame(renderer, target, scene, camera);
        mixer.setTime(0.5);
        const posed = CaptureFrame(renderer, target, scene, camera);
        if (strip.morphTargetInfluences[0] !== 0.5) {
            throw new Error("The reference line failed to sample its position morph");
        }
        return [rest, posed];
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture two poses of the glTF lights with the stock loader and PBR shader.
 * @return The original light arrangement and the animated spotlight sweep.
 */
export async function CaptureGltfPunctualLights() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { scene, animations } = await new GLTFLoader().loadAsync("/model.glb");
    const lights = [];
    scene.traverse(node => { if (node.isLight) lights.push(node); });
    const clip = animations.find(({ name }) => name === "SpotSweep");
    if (lights.filter(light => light.isPointLight).length !== 2 ||
        !lights.some(light => light.isDirectionalLight) ||
        !lights.some(light => light.isSpotLight) || !clip) {
        throw new Error("The reference model is missing attached lights or their clip");
    }

    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(96, 72);
    const camera = new THREE.OrthographicCamera(-1.5, 1.5, 1.125, -1.125, 0.1, 20);
    camera.position.z = 4;
    const mixer = new THREE.AnimationMixer(scene);
    mixer.clipAction(clip).play();
    renderer.setRenderTarget(target);
    renderer.setClearColor(0x000000, 1);
    try {
        return [0, 0.75].map(time => {
            mixer.setTime(time);
            return CaptureFrame(renderer, target, scene, camera);
        });
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render four camera shots through stock Three.js r187 glTF camera instances.
 * @return Perspective rest and animated, orthographic, and square default-aspect captures.
 */
export async function CaptureGltfCameras() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { scene, cameras, animations } = await new GLTFLoader().loadAsync("/model.glb");
    const wide = scene.getObjectByName("TrackingView");
    const ortho = scene.getObjectByName("OrthoView");
    const open = scene.getObjectByName("OpenView");
    const clone = scene.getObjectByName("AlternateView");
    if (cameras.length !== 4 || !wide?.isPerspectiveCamera || wide.aspect !== 4 / 3 ||
        !ortho?.isOrthographicCamera || ortho.near !== 0 || !open?.isPerspectiveCamera ||
        !clone?.isPerspectiveCamera || clone === wide || animations[0]?.name !== "Tracking") {
        throw new Error("The reference did not resolve the camera definitions and instances");
    }
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const wideTarget = new THREE.WebGLRenderTarget(96, 72);
    // Stock r187 uses aspect 1 when no ratio is supplied. Use a square View to match it.
    const squareTarget = new THREE.WebGLRenderTarget(96, 96);
    renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
    const mixer = new THREE.AnimationMixer(scene);
    mixer.clipAction(animations[0]).play();
    try {
        renderer.setRenderTarget(wideTarget);
        const rest = CaptureFrame(renderer, wideTarget, scene, wide);
        mixer.setTime(0.75);
        const posed = CaptureFrame(renderer, wideTarget, scene, wide);
        const parallel = CaptureFrame(renderer, wideTarget, scene, ortho);
        renderer.setRenderTarget(squareTarget);
        const defaultAspect = CaptureFrame(renderer, squareTarget, scene, open);
        return [rest, posed, parallel, defaultAspect];
    } finally {
        wideTarget.dispose();
        squareTarget.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render the compressed skinned mesh through the stock r187 loader and decoder.
 * @return The rest image and the same animated clip at three quarters of a second.
 */
export async function CaptureMeshopt() {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { MeshoptDecoder } = await import("three/addons/libs/meshopt_decoder.module.js");
    const { scene, animations, parser } = await new GLTFLoader()
        .setMeshoptDecoder(MeshoptDecoder).loadAsync("/model.glb");
    const folded = scene.getObjectByName("Fold");
    if (!folded?.isSkinnedMesh || folded.morphTargetDictionary?.FoldUp !== 0 ||
        animations[0]?.tracks.length !== 3) {
        throw new Error("The Three.js meshopt model lost its joints or Morph clip");
    }
    // r187 drops the interleaved stride when cloning a sparse accessor. Rebuild the
    // positions from the three views it decoded, preserving the authored replacement order.
    const positionIndex = parser.json.meshes[0].primitives[0].attributes.POSITION;
    const accessor = parser.json.accessors[positionIndex];
    const { sparse } = accessor;
    const [base, offsets, patches] = await Promise.all([
        accessor.bufferView, sparse.indices.bufferView, sparse.values.bufferView,
    ].map(index => parser.getDependency("bufferView", index).then(view => new DataView(view))));
    const stride = parser.json.bufferViews[accessor.bufferView].byteStride;
    const positions = new Float32Array(accessor.count * 3);
    for (let index = 0; index < accessor.count; ++index) {
        for (let component = 0; component < 3; ++component) {
            positions[index * 3 + component] = base.getFloat32(index * stride + component * 4, true);
        }
    }
    for (let i = 0; i < sparse.count; ++i) {
        const index = offsets.getUint16(i * 2, true);
        for (let component = 0; component < 3; ++component) {
            positions[index * 3 + component] = patches.getFloat32((i * 3 + component) * 4, true);
        }
    }
    for (const object of [folded, scene.getObjectByName("Static")]) {
        object.geometry.setAttribute("position", new THREE.BufferAttribute(positions, 3));
        object.geometry.boundingBox = null;
        object.geometry.boundingSphere = null;
    }
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(96, 72);
    const camera = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.1, 20);
    camera.position.z = 4;
    const light = new THREE.DirectionalLight(0xffffff, 2);
    light.position.set(0.1, 0.3, 1.5);
    scene.add(light);
    const mixer = new THREE.AnimationMixer(scene);
    mixer.clipAction(animations[0]).play();
    renderer.setRenderTarget(target);
    renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
    try {
        const rest = CaptureFrame(renderer, target, scene, camera);
        mixer.setTime(0.75);
        return [rest, CaptureFrame(renderer, target, scene, camera)];
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render the original Draco fixture with the decoder shipped by Three.js r187.
 * @param {boolean} captureSkin Whether to record evaluated skeletons and vertices.
 * @return The rest frame and the independently decoded joint and Morph pose.
 */
export async function CaptureDraco(captureSkin = false) {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const { DRACOLoader } = await import("three/addons/loaders/DRACOLoader.js");
    const decoder = new DRACOLoader().setDecoderPath("/addons/libs/draco/gltf/");
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(96, 72);
    try {
        const { scene, animations } = await new GLTFLoader().setDRACOLoader(decoder).loadAsync("/model.glb");
        const deformed = scene.getObjectByName("Deform");
        const copy = scene.getObjectByName("Copy");
        if (!deformed?.isSkinnedMesh || deformed.geometry !== copy?.geometry ||
            deformed.morphTargetDictionary?.Lift !== 0 || !deformed.geometry.getAttribute("uv1") ||
            !deformed.geometry.getAttribute("color")?.normalized || animations[0]?.tracks.length !== 2) {
            throw new Error("Three.js did not decode the shared Draco geometry and animation");
        }
        const camera = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.1, 20);
        camera.position.z = 4;
        const light = new THREE.DirectionalLight(0xffffff, 2);
        light.position.set(0.1, 0.3, 1.5);
        scene.add(light);
        const mixer = new THREE.AnimationMixer(scene);
        mixer.clipAction(animations[0]).play();
        renderer.setRenderTarget(target);
        renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
        const rest = CaptureFrame(renderer, target, scene, camera);
        if (captureSkin) rest.skin = DescribeSkin(scene, THREE);
        mixer.setTime(0.75);
        const posed = CaptureFrame(renderer, target, scene, camera);
        if (captureSkin) posed.skin = DescribeSkin(scene, THREE);
        if (rest.base64 === posed.base64) {
            throw new Error("Three.js Draco animation did not change the rest pose");
        }
        return [rest, posed];
    } finally {
        target.dispose();
        renderer.dispose();
        decoder.dispose();
    }
}

/**
 * @brief Render the glass, opaque control and region IDs under a matched camera.
 * @param {boolean} stress Include two metals and direct shadows.
 */
export async function CaptureDragon(stress) {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    const material = gltf.scene.getObjectByName("Dragon")?.material;
    if (!material?.isMeshPhysicalMaterial || material.transmission !== 1 || !material.thicknessMap ||
        Math.abs(material.thickness - 2.27) > 0.001 || Math.abs(material.attenuationDistance - 0.155) > 0.001) {
        throw new Error("Dragon Attenuation is missing its volume material");
    }
    const width = 720;
    const height = 480;
    const scene = new THREE.Scene();
    scene.environment = BuildStudioPanorama();
    const camera = new THREE.PerspectiveCamera(37, width / height, 0.1, 100);
    camera.position.set(0.45, 1.0, 6.6);
    camera.lookAt(0, 0.45, 0);
    const key = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.9, 0.77), 1.5);
    key.position.set(2, 4, 5);
    const fill = new THREE.DirectionalLight(new THREE.Color().setRGB(0.57, 0.73, 1), 0.55);
    fill.position.set(-2, 3, 3);
    scene.add(key, fill, new THREE.AmbientLight(new THREE.Color().setRGB(0.72, 0.81, 1), 0.22), gltf.scene);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false, preserveDrawingBuffer: true });
    renderer.setSize(width, height, false);
    renderer.toneMapping = THREE.ACESFilmicToneMapping;
    // A geometry background is linear in the transmission target and tone-mapped at display output.
    const background = new THREE.Mesh(
        new THREE.PlaneGeometry(160, 160),
        new THREE.MeshBasicMaterial({ color: new THREE.Color().setRGB(0.035, 0.055, 0.08) }));
    background.position.copy(camera.position).addScaledVector(camera.getWorldDirection(new THREE.Vector3()), 80);
    background.quaternion.copy(camera.quaternion);
    scene.add(background);

    const dragon = gltf.scene.getObjectByName("Dragon");
    const cloth = gltf.scene.getObjectByName("Cloth_Backdrop");
    if (!dragon?.isMesh || !cloth?.isMesh) {
        throw new Error("Dragon Attenuation is missing its dragon or cloth mesh");
    }
    const regions = [[dragon, 0xff0000], [cloth, 0x00ff00], [background, 0x000000]];
    if (stress) {
        renderer.shadowMap.enabled = true;
        renderer.shadowMap.type = THREE.PCFShadowMap;
        key.castShadow = true;
        key.shadow.mapSize.set(512, 512);
        Object.assign(key.shadow.camera, { left: -5, right: 5, top: 5, bottom: -5, near: 0.5, far: 20 });
        key.shadow.camera.updateProjectionMatrix();
        key.shadow.bias = -0.0003;
        key.shadow.normalBias = 0.01;
        key.shadow.radius = 2;
        cloth.receiveShadow = true;
        dragon.receiveShadow = true;
        const addMetal = (position, radius, color, roughness, region) => {
            const sphere = new THREE.Mesh(new THREE.SphereGeometry(radius, 48, 32),
                new THREE.MeshStandardMaterial({ color: new THREE.Color().setRGB(...color), metalness: 1, roughness }));
            sphere.position.set(...position);
            sphere.castShadow = sphere.receiveShadow = true;
            scene.add(sphere);
            regions.push([sphere, region]);
        };
        addMetal([-1.93, -0.40, 0.65], 0.40, [0.83, 0.47, 0.17], 0.18, 0x0000ff);
        addMetal([2.0, -0.46, 0.82], 0.35, [0.32, 0.61, 0.82], 0.5, 0xffff00);
    }
    try {
        const glass = CaptureFrame(renderer, null, scene, camera);
        material.transmission = 0;
        material.needsUpdate = true;
        const opaque = CaptureFrame(renderer, null, scene, camera);
        renderer.shadowMap.enabled = false;
        for (const [mesh, color] of regions) {
            mesh.material = new THREE.MeshBasicMaterial({ color, toneMapped: false });
        }
        return { frames: [glass, opaque], regions: CaptureFrame(renderer, null, scene, camera) };
    } finally {
        scene.environment.dispose();
        renderer.dispose();
    }
}

/** @brief Render a static unlit model with the NXR sample's bounding-box camera. */
function CaptureUnlitModel(gltf) {
    let textured = 0;
    gltf.scene.traverse((object) => {
        if (object.isMesh && object.material?.isMeshBasicMaterial && object.material.map) {
            ++textured;
        }
    });
    if (!textured) throw new Error("The asset is missing its unlit base-color texture");
    const box = new THREE.Box3().setFromObject(gltf.scene, true);
    const center = box.getCenter(new THREE.Vector3());
    const span = Math.max(box.getSize(new THREE.Vector3()).length(), 0.0001);
    const camera = new THREE.PerspectiveCamera(40, 1, span * 0.01, span * 8);
    camera.position.copy(center).addScaledVector(new THREE.Vector3(0.37, 0.24, 1.35), span);
    camera.lookAt(center);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(384, 384);
    try {
        renderer.setClearColor(new THREE.Color().setRGB(0.035, 0.055, 0.08), 1);
        renderer.setRenderTarget(target);
        return { textured, frames: [CaptureFrame(renderer, target, gltf.scene, camera)] };
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Load the supplied asset and render its named animation at fixed time samples.
 * @param {object} fixture Pinned camera, animation clip and pose settings.
 * @param {boolean} captureSkin Whether to record evaluated skeletons and vertices.
 * @returns {Promise<object>} Captures and observed skin and material properties.
 */
export async function CaptureModel(fixture, captureSkin = false) {
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    const gltf = await new GLTFLoader().loadAsync("/model.glb");
    if (fixture.unlit) return CaptureUnlitModel(gltf);
    const clip = THREE.AnimationClip.findByName(gltf.animations, fixture.clip);
    if (!clip || fixture.poses.some((pose) => pose.time >= clip.duration)) {
        throw new Error("The fixture requests a missing clip or out-of-range pose");
    }

    const materials = new Set();
    const jointCounts = [];
    const morphMeshes = [];
    gltf.scene.traverse((object) => {
        if (object.isMesh) {
            for (const material of [].concat(object.material)) {
                materials.add(material);
            }
        }
        if (object.isSkinnedMesh) {
            jointCounts.push(object.skeleton.bones.length);
        }
        if (object.morphTargetDictionary) {
            morphMeshes.push(object);
        }
    });
    const pbrMaterials = [...materials].filter((material) => material.isMeshStandardMaterial);
    const texturedMaterials = pbrMaterials.filter((material) => material.map && material.normalMap);
    const physicalMaterials = texturedMaterials.filter((material) => material.isMeshPhysicalMaterial &&
        material.specularColorMap && material.metalnessMap && Math.abs(material.ior - 1.45) < 0.0001);
    if (!jointCounts.length || Math.max(...jointCounts) !== fixture.joints || !pbrMaterials.length ||
        (fixture.physical && !physicalMaterials.length) ||
        texturedMaterials.length < fixture.minimumTexturedMaterials) {
        throw new Error("The model is missing the expected skin or PBR materials");
    }

    // Match NXR's linear output with identical ambient and directional lighting.
    const scene = new THREE.Scene();
    const width = 384;
    const height = 384;
    const camera = new THREE.PerspectiveCamera(45, width / height, 0.1, 100);
    camera.position.set(...fixture.eye);
    camera.lookAt(...fixture.lookAt);
    const key = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.9, 0.77), 2.8);
    key.position.set(...fixture.key);
    const fill = new THREE.DirectionalLight(new THREE.Color().setRGB(0.57, 0.73, 1), 0.55);
    fill.position.set(-2, 3, 3);
    scene.add(key, fill, new THREE.AmbientLight(new THREE.Color().setRGB(0.72, 0.81, 1), 0.8), gltf.scene);

    const mixer = new THREE.AnimationMixer(gltf.scene);
    mixer.clipAction(clip).play();
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const frames = [];
    try {
        renderer.toneMapping = THREE.NoToneMapping;
        renderer.setClearColor(new THREE.Color().setRGB(0.035, 0.055, 0.08), 1);
        renderer.setRenderTarget(target);
        for (const pose of fixture.poses) {
            mixer.setTime(pose.time);
            if (pose.morph) {
                const targets = morphMeshes.filter((mesh) => pose.morph in mesh.morphTargetDictionary);
                if (!targets.length) {
                    throw new Error("Missing model morph target " + pose.morph);
                }
                for (const mesh of targets) {
                    mesh.morphTargetInfluences[mesh.morphTargetDictionary[pose.morph]] = pose.weight;
                }
            }
            const frame = CaptureFrame(renderer, target, scene, camera);
            if (captureSkin) frame.skin = DescribeSkin(gltf.scene, THREE);
            frames.push(frame);
        }
    } finally {
        target.dispose();
        renderer.dispose();
    }

    return { frames, jointCounts, materials: pbrMaterials.length, textured: texturedMaterials.length,
        physical: physicalMaterials.length };
}
