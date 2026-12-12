/**
 * @file three-reference.mjs
 * @brief Compare NXR PPM captures with an actual Three.js WebGL render.
 */

import { readFile, writeFile } from "node:fs/promises";
import { createHash } from "node:crypto";
import { createServer } from "node:http";
import { createRequire } from "node:module";
import { once } from "node:events";
import { basename, dirname, extname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { CompareMsaaRaster, OutsideSsaaEdges } from "./msaa-fixture.mjs";
import { SpatialErrors } from "./three-official-spatial-quality.mjs";
import { CompareSkinState } from "./three-skin-state.mjs";
import { AddOfficialExampleAssets, OfficialExampleFrames, ParseOfficialExampleFlag,
    ReferenceOfficialFrames } from "./three-official-example.mjs";

const require = createRequire(import.meta.url);
const { chromium } = require(process.env.NXR_PLAYWRIGHT_MODULE ?? "playwright");
const [, , threeDirectory, ...args] = process.argv;
const pointCullingBenchmark = args[0] === "--point-culling-bench";
const drawRangeBenchmark = pointCullingBenchmark || args[0] === "--draw-range-bench";
const morphCullingBenchmark = args[0] === "--morph-culling-bench";
const denseMorphProfile = args[0] === "--dense-morph-profile";
const denseMorphBenchmark = denseMorphProfile || args[0] === "--dense-morph-bench";
const wideLineCullBenchmark = args[0] === "--wide-lines-cull-bench";
const worldLineBands = args[0] === "--wide-lines-world-cull-bench" ? 16 :
    args[0] === "--wide-lines-world-cull-bench=64" ? 64 : 0;
const wideLineGpuDashedBenchmark = args[0] === "--wide-lines-gpu-bench-dashed";
const cubeEnvironmentBenchmark = args[0] === "--cube-environment-bench";
const hdrBackground = args[0] === "--hdr-background";
const hdrEnvironmentBenchmark = hdrBackground || args[0] === "--hdr-environment-atlas";
const glassBenchmarkLighting = args[0] === "--frosted-glass-lit-bench";
const glassBenchmark = args[0] === "--frosted-glass-bench" || glassBenchmarkLighting;
const materialLightBenchmark = args[0] === "--material-light-room-bench";
const official = ParseOfficialExampleFlag(args[0]);
const officialKind = official?.kind;
const officialBenchmark = Boolean(official?.benchmark);
const wideLineGpuBenchmark = wideLineGpuDashedBenchmark || args[0] === "--wide-lines-gpu-bench";
const wideLinesBenchmark = wideLineGpuBenchmark || wideLineCullBenchmark || worldLineBands !== 0 ||
    args[0] === "--wide-lines-bench=1000000";
const fixture = officialKind ? "official-" + officialKind :
    ["--dragon", "--dragon-stress"].includes(args[0]) ? "dragon" : args[0] === "--model" ? "model" :
    wideLinesBenchmark ? "wide-lines-bench" : glassBenchmark ? "frosted-glass-bench" :
    hdrEnvironmentBenchmark ? "hdr-environment-atlas" :
    denseMorphBenchmark ? "dense-morph-bench" :
    morphCullingBenchmark ? "morph-culling-bench" :
    pointCullingBenchmark ? "point-culling-bench" :
    drawRangeBenchmark ? "draw-range-bench" :
    args[0] === "--clearcoat" ? "clearcoat" :
    args[0] === "--anisotropy" ? "anisotropy" :
    args[0] === "--iridescence" ? "iridescence" :
    args[0] === "--sheen" ? "sheen" :
    args[0] === "--rough-diffuse" ? "rough-diffuse" :
    args[0] === "--dispersion" ? "dispersion" :
    args[0] === "--fbx-morph" ? "fbx-morph" :
    args[0] === "--fbx-animation" ? "fbx-animation" :
    args[0] === "--obj" ? "obj" :
    args[0] === "--unlit-alpha" ? "unlit-alpha" :
    args[0] === "--vertex-colors" ? "vertex-colors" :
    args[0] === "--gltf-points" ? "gltf-points" :
    args[0] === "--gltf-point-morph" ? "gltf-point-morph" :
    args[0] === "--gltf-triangle-modes" ? "gltf-triangle-modes" :
    ["--gltf-lines", "--gltf-lines-stock"].includes(args[0]) ? "gltf-lines" :
    args[0] === "--gltf-punctual" ? "gltf-punctual" :
    args[0] === "--gltf-cameras" ? "gltf-cameras" :
    args[0] === "--gltf-instancing" ? "gltf-instancing" :
    materialLightBenchmark || args[0] === "--material-light-room" ? "material-light-room" :
    args[0] === "--gltf-variants" ? "gltf-variants" :
    args[0] === "--animation-blend" ? "animation-blend" :
    args[0] === "--animation-additive" ? "animation-additive" :
    args[0] === "--draco" ? "draco" :
    args[0] === "--meshopt" ? "meshopt" :
    args[0] === "--basis-textures" ? "basis-textures" :
    args[0] === "--webp-textures" ? "webp-textures" :
    args[0] === "--webp-bath" ? "webp-bath" :
    args[0] === "--avif-forest" ? "avif-forest" :
    args[0] === "--normal-tangent" ? "normal-tangent" :
    args[0] === "--normal-tangent-ibl" ? "normal-tangent-ibl" :
    ["--gltf-uv", "--gltf-uv-spec"].includes(args[0]) ? "gltf-uv" :
    args[0] === "--frosted-glass" ? "frosted" : args[0] === "--frosted-glass-msaa" ? "frosted-msaa" :
    args[0] === "--fxaa" ? "fxaa" :
    args[0] === "--fxaa-input" ? "fxaa-input" : args[0] === "--hdr-output" ? "hdr-output" :
    args[0] === "--tone-mapping" ? "tone-mapping" :
    args[0] === "--afterimage" ? "afterimage" :
    args[0] === "--glitch" ? "glitch" :
    args[0] === "--transition" ? "transition" :
    args[0] === "--mask" ? "mask" :
    args[0] === "--save-pass" ? "save-pass" :
    args[0] === "--ssao" ? "ssao" :
    ["--sao", "--sao-stock"].includes(args[0]) ? "sao" :
    ["--gtao", "--gtao-stock"].includes(args[0]) ? "gtao" :
    ["--ssr", "--ssr-stock"].includes(args[0]) ? "ssr" :
    args[0] === "--planar-reflection" ? "planar-reflection" :
    args[0] === "--depth-mirror" ? "depth-mirror" :
    args[0] === "--shader-pass" ? "shader-pass" :
    args[0] === "--bokeh" ? "bokeh" : args[0] === "--bokeh-ortho" ? "bokeh-ortho" :
    args[0] === "--unreal-bloom" ? "unreal-bloom" :
    args[0] === "--unreal-bloom-wide" ? "unreal-bloom-wide" :
    args[0] === "--smaa" ? "smaa" :
    args[0] === "--lut" ? "lut" :
    args[0] === "--texture-overlay" ? "texture-overlay" :
    args[0] === "--cube-texture" ? "cube-texture" :
    args[0] === "--render-pixelated" ? "render-pixelated" :
    args[0] === "--outline" ? "outline" :
    args[0] === "--halftone" || args[0] === "--halftone-flat" ? args[0].slice(2) :
    args[0] === "--lod-layers" ? "lod-layers" :
    args[0] === "--camera-view-offset" ? "camera-view-offset" :
    args[0] === "--clipping-planes" ? "clipping-planes" :
    args[0] === "--material-clipping" ? "material-clipping" :
    args[0] === "--points" ? "points" :
    args[0] === "--wide-lines" ? "wide-lines" :
    args[0] === "--wireframe" ? "wireframe" :
    args[0] === "--shadow-material" ? "shadow-material" :
    args[0] === "--sprites" ? "sprites" :
    args[0] === "--render-order" ? "render-order" :
    args[0] === "--material-blending" ? "material-blending" :
    args[0] === "--custom-blending" ? "custom-blending" :
    args[0] === "--depth-controls" ? "depth-controls" :
    args[0] === "--depth-functions" ? "depth-functions" :
    args[0] === "--color-write" ? "color-write" :
    args[0] === "--polygon-offset" ? "polygon-offset" :
    args[0] === "--transparent-faces" ? "transparent-faces" :
    args[0] === "--transmission-backfaces" ? "transmission-backfaces" :
    args[0] === "--material-sides" ? "material-sides" :
    args[0] === "--depth-material" ? "depth-material" :
    args[0] === "--wide-lines-aa" ? "wide-lines-aa" :
    args[0] === "--msaa" ? "msaa" :
    args[0] === "--draw-range" ? "draw-range" :
    args[0] === "--alpha-hash" ? "alpha-hash" :
    args[0] === "--basic-maps" ? "basic-maps" :
    args[0] === "--scene-override" ? "scene-override" :
    args[0] === "--material-groups" ? "material-groups" :
    args[0] === "--morph-colors" ? "morph-colors" :
    args[0] === "--instance-morphs" ? "instance-morphs" :
    args[0] === "--alpha-to-coverage" ? "alpha-to-coverage" :
    args[0] === "--ssaa" ? "ssaa" :
    args[0] === "--taa" ? "taa" :
    args[0] === "--punctual-decay" ? "punctual-decay" :
    args[0] === "--rect-area-light" ? "rect-area-light" :
    args[0] === "--cube-camera" ? "cube-camera" :
    args[0] === "--cube-environment" || cubeEnvironmentBenchmark ? "cube-environment" :
    args[0] === "--fog-linear" || args[0] === "--fog-exp2" ? args[0].slice(2) :
    args[0] === "--light-probe" ? "light-probe" :
    args[0] === "--hemisphere" ? "hemisphere" :
    args[0] === "--classic-environment" ? "classic-environment" :
    args[0] === "--basic-environment" ? "basic-environment" :
    args[0] === "--lambert" ? "lambert" :
    args[0] === "--toon" ? "toon" :
    ["--matcap", "--matcap-ortho"].includes(args[0]) ? args[0].slice(2) :
    args[0] === "--lit" ? "lit" : args[0] === "--srgb" ? "srgb" : "unlit";
const dragonStress = args[0] === "--dragon-stress";
const khronosUv = args[0] === "--gltf-uv-spec";
const khronosCorrection = khronosUv || args[0] === "--gltf-lines";
const fixtureCaptures = new Map([
    ["clearcoat", "CaptureClearcoat"],
    ["anisotropy", "CaptureAnisotropy"],
    ["iridescence", "CaptureIridescence"],
    ["sheen", "CaptureSheen"],
    ["rough-diffuse", "CaptureRoughDiffuse"],
    ["dispersion", "CaptureDispersion"],
    ["fbx-morph", "CaptureFbxBlendShape"],
    ["fbx-animation", "CaptureFbxAnimation"],
    ["gltf-uv", "CaptureGltfOpacity"],
    ["unlit-alpha", "CaptureUnlitAlpha"],
    ["vertex-colors", "CaptureVertexColors"],
    ["gltf-points", "CaptureGltfPoints"],
    ["gltf-point-morph", "CaptureGltfPointMorph"],
    ["gltf-triangle-modes", "CaptureGltfTriangleModes"],
    ["gltf-lines", "CaptureGltfLines"],
    ["gltf-punctual", "CaptureGltfPunctualLights"],
    ["gltf-cameras", "CaptureGltfCameras"],
    ["gltf-instancing", "CaptureGltfInstancing"],
    ["material-light-room", "CaptureMaterialLightRoom"],
    ["gltf-variants", "CaptureGltfMaterialVariants"],
    ["animation-blend", "CaptureAnimationBlend"],
    ["animation-additive", "CaptureAnimationAdditive"],
    ["draco", "CaptureDraco"],
    ["meshopt", "CaptureMeshopt"],
    ["basis-textures", "CaptureBasisTextures"],
    ["webp-textures", "CaptureWebpTextures"],
    ["webp-bath", "CaptureWebpBath"],
    ["avif-forest", "CaptureAvifForest"],
    ["normal-tangent", "CaptureNormalTangent"],
    ["normal-tangent-ibl", "CaptureNormalTangentIbl"],
]);
const modelCapture = fixture === "model" || fixture === "dragon" || fixtureCaptures.has(fixture);
const objCapture = fixture === "obj";
const captureFiles = args.slice(modelCapture || objCapture || hdrEnvironmentBenchmark ? 2 : fixture === "unlit" ? 0 : 1);
const cubeFixture = ["cube-camera", "cube-environment"].includes(fixture);
if (cubeFixture && captureFiles.length % 2 !== 0) {
    throw new Error("Supply the initial and refreshed cube captures for each backend");
}
const referenceOutput = process.env.NXR_REFERENCE_PPM;
const compareSkinState = process.env.NXR_COMPARE_SKIN_STATE === "1";
if (compareSkinState && (!["model", "draco"].includes(fixture) || !captureFiles.length)) {
    throw new Error("NXR_COMPARE_SKIN_STATE requires --model or --draco and the native capture paths");
}
/*
 * Keep the portable software baseline for standalone comparisons.
 * Verify hardware selections against the browser renderer before accepting pixels.
 */
const referenceAngle = process.env.NXR_REFERENCE_ANGLE ?? "swiftshader";
if (!["swiftshader", "metal", "d3d11"].includes(referenceAngle)) {
    throw new Error("NXR_REFERENCE_ANGLE must be swiftshader, metal or d3d11");
}
const saoPixelCenter = args[0] === "--sao" && referenceAngle === "metal";
const stockSao = fixture === "sao" && !saoPixelCenter;
const stockGtao = args[0] === "--gtao-stock";
const stockSsr = args[0] === "--ssr-stock";
const postInputPath = fixture === "fxaa" ? process.env.NXR_FXAA_INPUT
    : fixture === "smaa" ? process.env.NXR_SMAA_INPUT : undefined;
const sharedPostInput = postInputPath ? await ReadPpm(postInputPath) : null;

if (hdrEnvironmentBenchmark && (!threeDirectory || !args[1])) {
    throw new Error("Usage: node benchmark/tests/three-reference.mjs THREE_DIRECTORY "
        + "[--hdr-environment-atlas|--hdr-background] "
        + "{royal_esplanade_2k,spruit_sunrise_2k}.hdr.jpg [NXR.ppm ...]");
}

if (!threeDirectory || (!wideLinesBenchmark && !drawRangeBenchmark && !morphCullingBenchmark &&
        !denseMorphBenchmark && !cubeEnvironmentBenchmark && !glassBenchmark && !officialBenchmark &&
        !hdrEnvironmentBenchmark && !materialLightBenchmark &&
        captureFiles.length === 0 && !referenceOutput) ||
    ((modelCapture || objCapture) && !args[1])) {
    throw new Error("Usage: node benchmark/tests/three-reference.mjs THREE_DIRECTORY [--official-cube | --official-cube-bench | --official-rect-area | --official-rect-area-bench | --official-instancing-dynamic | --official-instancing-dynamic-bench | --official-instancing-morph | --official-instancing-morph-bench | --official-instancing-performance | --official-instancing-performance-bench | --official-transmission | --official-transmission-bench | --official-soldier | --official-soldier-bench | --srgb | --lit | --lambert | --toon | --matcap | --matcap-ortho | --classic-environment | --basic-environment | --hemisphere | --light-probe | --fog-linear | --fog-exp2 | --punctual-decay | --rect-area-light | --clearcoat FILE.gltf | --anisotropy FILE.gltf | --iridescence FILE.gltf | --sheen FILE.gltf | --rough-diffuse FILE.gltf | --dispersion FILE.gltf | --fbx-morph FILE.fbx | --fbx-animation FILE.fbx | --obj FILE.obj | --unlit-alpha FILE.gltf | --vertex-colors FILE.gltf | --gltf-points FILE.gltf | --gltf-point-morph FILE.gltf | --gltf-triangle-modes FILE.gltf | --gltf-lines FILE.gltf | --gltf-lines-stock FILE.gltf | --gltf-punctual FILE.gltf | --gltf-cameras FILE.gltf | --gltf-instancing FILE.gltf | --gltf-variants FILE.gltf | --animation-blend FILE.gltf | --animation-additive FILE.gltf | --draco FILE.glb | --meshopt FILE.glb | --basis-textures FILE.gltf | --webp-textures FILE.gltf | --webp-bath FILE.glb | --avif-forest FILE.glb | --normal-tangent FILE.glb | --normal-tangent-ibl FILE.glb | --gltf-uv FILE.gltf | --gltf-uv-spec FILE.gltf | --fxaa | --fxaa-input | --smaa | --lut | --texture-overlay | --cube-texture | --cube-camera | --cube-environment | --cube-environment-bench | --render-pixelated | --outline | --halftone | --halftone-flat | --lod-layers | --camera-view-offset | --clipping-planes | --material-clipping | --points | --wireframe | --shadow-material | --sprites | --render-order | --material-blending | --custom-blending | --depth-controls | --depth-functions | --color-write | --polygon-offset | --transparent-faces | --transmission-backfaces | --material-sides | --depth-material | --wide-lines | --wide-lines-aa | --wide-lines-bench=1000000 | --wide-lines-cull-bench | --wide-lines-world-cull-bench[=64] | --wide-lines-gpu-bench | --wide-lines-gpu-bench-dashed | --msaa | --alpha-to-coverage | --alpha-hash | --basic-maps | --scene-override | --material-groups | --morph-colors | --instance-morphs | --dense-morph-bench | --dense-morph-profile | --draw-range | --draw-range-bench | --point-culling-bench | --ssaa | --taa | --hdr-output | --tone-mapping | --afterimage | --glitch | --transition | --mask | --save-pass | --ssao | --sao | --sao-stock | --gtao | --gtao-stock | --ssr | --ssr-stock | --planar-reflection | --depth-mirror | --shader-pass | --bokeh | --bokeh-ortho | --unreal-bloom | --unreal-bloom-wide | --frosted-glass | --frosted-glass-msaa | --frosted-glass-bench | --frosted-glass-lit-bench | --model FILE.glb | --dragon FILE.glb | --dragon-stress FILE.glb | --material-light-room FILE.glb | --material-light-room-bench FILE.glb] [NXR.ppm ...]\nSet NXR_REFERENCE_PPM to write reference images.");
}

// GitHub's r187 binaries are pinned by hash so a substituted asset cannot alter the baseline.
const modelFixtures = new Map([
    ["gltf-animation-blend.gltf", {
        sha256: "15f5987afde13bea6b6e441cb13ad27a841e1e93b242b29285742351dc15c077",
        poses: ["single", "weighted", "fade midpoint", "fade end"],
    }],
    ["gltf-material-variants.gltf", {
        sha256: "f4351ef53dea42d570093cc422bdf6b9a2482e15c52422225399912d5fb0e95c",
        poses: ["base", "Glaze", "Ink", "Archive"],
    }],
    ["gltf-material-variants.glb", {
        sha256: "1368c7f5d04162aee524de7dc698bee5023842f6090f2def19e29eccb80f3340",
        poses: ["base", "Glaze", "Ink", "Archive"],
    }],
    ["gltf-instancing.gltf", {
        sha256: "f3f681ea4d75ffb59392c50356a997392a4aaeeb345577d20f7a93d655c43fd6",
        poses: ["authored instances", "independent edit"],
    }],
    ["gltf-instancing.glb", {
        sha256: "b7d5a6c98178d0a54835e7ff28d745abee415b31112fc900afc9bb1f667b42f2",
        poses: ["authored instances", "independent edit"],
    }],
    ["gltf-draco.glb", {
        sha256: "f8474f4362c23717e2778931914812a0a098809c859df96a02b6f26e3b317f4a",
        poses: ["rest", "joint and Morph"],
    }],
    ["gltf-draco.gltf", {
        sha256: "bb5954bc387d295bc6b15ec3c65f5d6f9b7a9c477cb519d2a29e8244169662cf",
        poses: ["rest", "joint and Morph"],
    }],
    ["gltf-basis-textures.gltf", {
        sha256: "f3adbdeee375ea75d10613fe535e032ae8fe8904dbe3e6f4bcef02cf9c36745c",
        poses: ["authored ETC1S and UASTC mipmaps"],
    }],
    ["gltf-webp.gltf", {
        sha256: "e801e4997fe5eae87faad97ade1fcd65df027d6869c69fd21d361d8036b7f44f",
        poses: ["lossless blend, lossy mask and PBR"],
    }],
    ["gltf-webp.glb", {
        sha256: "4fb1c3985f5f9e9955c6a590f0f28488553b462b5885e20371fc9c4cabf1accc",
        poses: ["lossless blend, lossy mask and PBR"],
    }],
    ["bath_day.glb", {
        sha256: "94966c9edee8cffd0cbc81927eb9e0e399aa04ae8c29e5f4c76bc31207f10d08",
        poses: ["Bath Day at 0.125 s", "Bath Day at 0.625 s"],
    }],
    ["forest_house.glb", {
        sha256: "d7e567c978c1b266744e20f8418f29e90591e38a2bd6fdb5220c3b9eed91a137",
        poses: ["Forest House"],
    }],
    ["NormalTangentTest.glb", {
        sha256: "5ac0932355ae1ea05a7485eeddcc3f1fbe56c678e00b519075feced80e9e9d6a",
        poses: ["derivative tangents, front", "derivative tangents, back"],
    }],
    ["NormalTangentMirrorTest.glb", {
        sha256: "31ce5f3c873fc55531a17ccacf001e3d1d482a508695aa826fa79cc196e0ce78",
        poses: ["authored mirrored tangents, front", "authored mirrored tangents, back"],
    }],
    ["meshopt-ext.gltf", {
        sha256: "0a205330998ba9d432c28b3e89a4c92df82ae853d60859bf974278bfc7c66861",
        poses: ["rest", "joint and Morph"],
    }],
    ["meshopt-khr.glb", {
        sha256: "70a504452839e7a67275b10bd60bd9e5e6cf8449371bb744eda9b08d386f1a61",
        poses: ["rest", "joint and Morph"],
    }],
    ["gltf-rough-diffuse.gltf", {
        sha256: "83ced224bb39aa9419e87d57a7fe9a78cadb7f8dc25c1e31620eed7d0c492250",
        poses: ["directional", "studio IBL"],
    }],
    ["gltf-rough-diffuse.glb", {
        sha256: "78bc9d0aaea781788a7935087b7d12cd631282284534ef80b460095b77bde7db",
        poses: ["directional", "studio IBL"],
    }],
    ["coffeeMug.glb", {
        sha256: "e2e396ef7de65cbe42a949d00b4d5e1bde4ad539d717c96ab948e975ae6405ed",
        unlit: true, poses: [{}],
    }],
    ["Michelle.glb", {
        sha256: "7a87e15a99ccbc5e5877be66e1e4ecae0a581adcafa0cce1a5569f49909e968e",
        clip: "SambaDance", joints: 65, physical: true, minimumTexturedMaterials: 1,
        eye: [0.85, 1.55, 3.4], lookAt: [0, 0.88, 0], key: [2, 4, 5],
        poses: [{ time: 0.45 }, { time: 1.25 }, { time: 2.1 }],
    }],
    ["Soldier.glb", {
        sha256: "dfb230fc1f942f259dd00281a1186953ad602fc5d69067ce63e24b2aa439736b",
        clip: "Walk", joints: 49, minimumTexturedMaterials: 2,
        eye: [1, 2, -3], lookAt: [0, 1, 0], key: [-2, 4, -4],
        poses: [{ time: 0.14 }, { time: 0.58 }],
    }],
    ["RobotExpressive.glb", {
        sha256: "047f5e5fb3bb6d378bd1df16ca6137f2a596c99b3a1b5690b4020c05aaf6f319",
        clip: "Walking", joints: 43, minimumTexturedMaterials: 0,
        eye: [-4, 3, 9], lookAt: [0, 1.9, 0], key: [3, 5, 6],
        poses: [{ time: 0.15 }, { time: 0.55 }, { time: 0.55, morph: "Angry", weight: 1 }],
    }],
]);
// The browser has access only to the local test scene and the pinned Three.js modules.
const assets = new Map([
    ["/", { mime: "text/html", body: '<!doctype html><script type="importmap">'
        + '{"imports":{"three":"/three/three.module.js","three/addons/":"/addons/"}}</script>' }],
    ["/scene.mjs", {
        mime: "text/javascript",
        file: fileURLToPath(new URL("./three-scene.mjs", import.meta.url)),
    }],
    ["/msaa-fixture.mjs", {
        mime: "text/javascript",
        file: fileURLToPath(new URL("./msaa-fixture.mjs", import.meta.url)),
    }],
    ["/three/three.module.js", {
        mime: "text/javascript",
        file: join(threeDirectory, "build", "three.module.js"),
    }],
    ["/three/three.core.js", {
        mime: "text/javascript",
        file: join(threeDirectory, "build", "three.core.js"),
    }],
]);
const profileCompletedFrames =
    glassBenchmark || officialBenchmark || hdrEnvironmentBenchmark || denseMorphProfile || materialLightBenchmark;
if (profileCompletedFrames) {
    assets.set("/frame-completion.mjs", {
        mime: "text/javascript",
        file: fileURLToPath(new URL("./three-frame-completion.mjs", import.meta.url)),
    });
}
if (hdrEnvironmentBenchmark) {
    const image = await readFile(args[1]);
    const digest = createHash("sha256").update(image).digest("hex");
    // Both official panoramas are pinned so comparisons use the same JPEG and gain map.
    const expected = [
        "b05a664c5fb022ddc6104f253a6684570e99876d30b41a220c8dea4482df6d64", // Royal Esplanade
        "867a853b9076fd7e6a6e0f38ca5f613ff6bbc672191720bf24af828e6384b62d", // Spruit Sunrise
    ];
    if (!expected.includes(digest)) {
        throw new Error("The HDR benchmark requires an official Three.js r187 panorama");
    }
    assets.set("/environment.jpg", { mime: "image/jpeg", body: image });
    assets.set("/hdr-environment.mjs", {
        mime: "text/javascript",
        file: fileURLToPath(new URL("./three-hdr-environment.mjs", import.meta.url)),
    });
    assets.set("/addons/loaders/UltraHDRLoader.js", {
        mime: "text/javascript",
        file: join(threeDirectory, "examples", "jsm", "loaders", "UltraHDRLoader.js"),
    });
}
if (fixture === "material-light-room") {
    for (const name of ["RectAreaLightUniformsLib.js", "RectAreaLightTexturesLib.js"]) {
        assets.set("/addons/lights/" + name, {
            mime: "text/javascript",
            file: join(threeDirectory, "examples", "jsm", "lights", name),
        });
    }
}
if (officialKind) {
    await AddOfficialExampleAssets(assets, threeDirectory, officialKind);
}
if (cubeFixture) {
    assets.set("/cube-camera.mjs", {
        mime: "text/javascript",
        file: fileURLToPath(new URL("./three-cube-camera.mjs", import.meta.url)),
    });
}
if (fixture === "rect-area-light") {
    assets.set("/rect-area.mjs", {
        mime: "text/javascript",
        file: fileURLToPath(new URL("./three-rect-area.mjs", import.meta.url)),
    });
    for (const addon of ["RectAreaLightUniformsLib.js", "RectAreaLightTexturesLib.js"]) {
        assets.set("/addons/lights/" + addon, {
            mime: "text/javascript",
            file: join(threeDirectory, "examples", "jsm", "lights", addon),
        });
    }
}
if (wideLinesBenchmark || glassBenchmark) {
    assets.set("/wide-lines-bench.mjs", {
        mime: "text/javascript",
        file: fileURLToPath(new URL("./three-wide-lines-bench.mjs", import.meta.url)),
    });
    for (const addon of ["LineMaterial.js", "LineSegments2.js", "LineSegmentsGeometry.js"]) {
        assets.set("/addons/lines/" + addon, {
            mime: "text/javascript",
            file: join(threeDirectory, "examples/jsm/lines", addon),
        });
    }
}
for (const addon of ["shaders/FXAAShader.js", "shaders/OutputShader.js", "postprocessing/Pass.js",
    "postprocessing/OutputPass.js", "shaders/AfterimageShader.js", "shaders/CopyShader.js",
    "postprocessing/AfterimagePass.js", "postprocessing/GlitchPass.js", "shaders/DigitalGlitch.js",
    "postprocessing/RenderTransitionPass.js", "postprocessing/EffectComposer.js",
    "postprocessing/RenderPass.js", "postprocessing/MaskPass.js", "postprocessing/SavePass.js",
    "postprocessing/SSAOPass.js", "shaders/SSAOShader.js", "math/SimplexNoise.js",
    "postprocessing/SAOPass.js", "shaders/SAOShader.js", "shaders/DepthLimitedBlurShader.js",
    "postprocessing/GTAOPass.js", "shaders/GTAOShader.js", "shaders/PoissonDenoiseShader.js",
    "postprocessing/SSRPass.js", "shaders/SSRShader.js",
    "objects/Reflector.js",
    "objects/ReflectorForSSRPass.js",
    "shaders/ColorifyShader.js",
    "shaders/BrightnessContrastShader.js",
    "postprocessing/CubeTexturePass.js",
    "lights/LightProbeGenerator.js",
    "postprocessing/RenderPixelatedPass.js",
    "postprocessing/OutlinePass.js",
    "postprocessing/SSAARenderPass.js",
    "postprocessing/TAARenderPass.js",
    "postprocessing/BokehPass.js", "shaders/BokehShader.js",
    "postprocessing/UnrealBloomPass.js", "shaders/LuminosityHighPassShader.js",
    "postprocessing/SMAAPass.js", "shaders/SMAAShader.js",
    "postprocessing/LUTPass.js", "postprocessing/TexturePass.js", "postprocessing/ShaderPass.js",
    "loaders/LUTCubeLoader.js",
    "loaders/LUT3dlLoader.js", "loaders/LUTImageLoader.js",
    "postprocessing/HalftonePass.js", "shaders/HalftoneShader.js"]) {
    assets.set("/addons/" + addon, { mime: "text/javascript", file: join(threeDirectory, "examples", "jsm", addon) });
}
if (fixture === "lut") {
    for (const name of ["color-grade.cube", "color-grade.3dl"]) {
        assets.set("/" + name, {
            mime: "text/plain",
            file: fileURLToPath(new URL("./assets/" + name, import.meta.url)),
        });
    }
}
if (fixture === "wide-lines" || fixture === "wide-lines-aa") {
    for (const name of ["LineMaterial", "LineSegments2", "LineSegmentsGeometry", "Line2", "LineGeometry"]) {
        assets.set("/addons/lines/" + name + ".js", {
            mime: "text/javascript",
            file: join(threeDirectory, "examples", "jsm", "lines", name + ".js"),
        });
    }
}

let model;
let objKind;
if (objCapture) {
    const name = basename(args[1]);
    const cases = new Map([["male02.obj", "character"], ["obj-materials.obj", "cards"],
        ["obj-primitives.obj", "primitives"], ["obj-vertex-cloud.obj", "cloud"]]);
    objKind = cases.get(name);
    if (!objKind) {
        throw new Error("Expected a pinned OBJ fixture: " + [...cases.keys()].join(", "));
    }
    const colorPng = ["obj color.png", "08140f1cbe4cf428d5e623113b744915b786c6b83a900f2389304ad49fddd70a"];
    const pins = objKind === "cloud" ? [
        [name, "cf9362cefe5071ece99efc96990dc2fde287a06c9b9e5674bec36bb1b3c8a052", "model.obj"],
    ] : objKind === "primitives" ? [
        [name, "6d2d8ff407da82d979e2d2207127b7a1ef0a5949e664132c0a75b7db4731ebc4", "model.obj"],
        ["obj-primitives.mtl", "4cae6300d837cfdc03e5fc0da4c5250cd0e3e8703ac2cf0d46a3ae7a205d4d50", "materials.mtl"],
        colorPng,
    ] : objKind === "cards" ? [
        [name, "af4fd4d1a2632399f7b393f16bc905166f09a57f87ed90f256f697cee0e9edfb", "model.obj"],
        ["obj-materials.mtl", "6e71a7ea3e61a2257e9ef811aadbe394911f1a1fa7883decbf6ae509fc52511c", "materials.mtl"],
        colorPng,
        ["obj data.png", "32ceaf26e3845002fb1963bf6a17c39a7557cbd91d0fb98ad2c7776aab5a43d9"],
    ] : [
        [name, "6e521dceb9cf5b0d9b375c607364f23c7a9db7d56a135f2a74c2da698b7671b3", "model.obj"],
        ["male02.mtl", "a1d2f6df681197208221b74e6c32d74207a38fb84119ed55452998ed24b0e8ce", "materials.mtl"],
        ["01_-_Default1noCulling.JPG", "3259a89133a08c2063a565b3eaaa442ba9b9521117ffdddc88d4ae7079b05803"],
        ["male-02-1noCulling.JPG", "672bbeb356bbe8a1e30790412573e6794fd2adf69ebc38bbdf090ab811141ab3"],
        ["orig_02_-_Defaul1noCulling.JPG", "303095f93c5f72c65a744e4ab47fe967332a69ea4b4206b8cefcae13cf5a2291"],
    ];
    const directory = dirname(args[1]);
    for (const [file, hash, route] of pins) {
        const body = await readFile(join(directory, file));
        if (createHash("sha256").update(body).digest("hex") !== hash) {
            throw new Error(`Unexpected OBJ fixture bytes in ${file}`);
        }
        const mime = route ? "text/plain" : file.endsWith(".png") ? "image/png" : "image/jpeg";
        assets.set("/obj-source/" + encodeURIComponent(route ?? file), { mime, body });
    }
    for (const addon of ["loaders/OBJLoader.js", "loaders/MTLLoader.js"]) {
        assets.set("/addons/" + addon, { mime: "text/javascript", file: join(threeDirectory, "examples", "jsm", addon) });
    }
}
if (sharedPostInput) {
    assets.set("/postprocess-input", {
        mime: "application/octet-stream", body: sharedPostInput.pixels,
    });
}
if (modelCapture) {
    model = fixture === "dragon" ? {
        sha256: "ec97df715d4207c0e39b60c329db43032872794df60e1279b7652314cf0a999e",
        poses: [true, false],
    } : fixture === "clearcoat" ? {
        sha256: "9ec1a419bc88cf248c837e76075fc5c8c65a68f20d5af9056391fb0b12f7a7bb",
        poses: ["direct", "environment"],
    } : fixture === "anisotropy" ? {
        sha256: "d6cb8f726067562d82164c8a3050ff41a171bc4ab9321989f0acc2035f8513f0",
        poses: ["direct", "environment"],
    } : fixture === "iridescence" ? {
        sha256: "6c9e2d5133c9ea3129c587735befa585d0ab5f80b6a14732d0ccf6075801f5ee",
        poses: ["direct", "environment"],
    } : fixture === "sheen" ? {
        sha256: "955084f34a81e238ca7885c132e10544f38c2b2820d9ba7a1f4a75d0928be37f",
        poses: ["direct", "environment"],
    } : fixture === "dispersion" ? {
        sha256: "4c1e1941b91e157793ec2a56b0ee68d3c60fe975ca999bb4be744f9cf77d6b2c",
        poses: ["spectral", "single index"],
    } : fixture === "fbx-morph" ? {
        sha256: "8a3d7775324f480abc282eb007e3f319780060eedcef238c3af99df5961399b8",
        poses: [0, 0.5, 1],
    } : fixture === "fbx-animation" ? {
        sha256: "b9003ee562c87bf03051c3a502411b0808d3513f1d74a2011f7530d9f067069f",
        poses: [0.45, 1.25, 2.1],
    } : fixture === "gltf-uv" ? {
        sha256: "bbc9615b0dc8644d10473e91b7fcc78e59c0cae1b09e92aa5ac578f50f468114",
        poses: ["authored", "faded"],
    } : fixture === "unlit-alpha" ? {
        sha256: "2b94df8a41b78b87f953859e965f8f1709446a7e1216c1b59cd96d92d0cb4973",
        poses: ["authored"],
    } : fixture === "vertex-colors" ? {
        sha256: "b033f43f958314fb5882604f6b2c95a43702f4d532a8b9fd2ad4afe8c275101d",
        poses: ["rest", "animated"],
    } : fixture === "gltf-points" ? {
        sha256: {
            "gltf-points.gltf": "830fa039c4c2881aa48d84e6b474cad4885bf2e17ffefba4cd219e24ccc3b015",
            "gltf-points.glb": "a2ce50d34519f5b7051157388a608b54aa91dcfc261a2e4dbd63b729b6acbb8e",
        }[basename(args[1])],
        poses: ["authored", "enlarged and animated"],
    } : fixture === "gltf-point-morph" ? {
        sha256: {
            "gltf-point-morph.gltf": "ea64293fee299a97bcebd17fbde271accdda464aba8ff07d56c87ccbb01a96e2",
            "gltf-point-morph.glb": "cb968b730f031e87ebe99eb5a66b4445c6be884b446941045bdc7b37ff842af0",
        }[basename(args[1])],
        poses: ["rest", "single pixel", "nine pixels"],
    } : fixture === "gltf-triangle-modes" ? {
        sha256: {
            "gltf-triangle-modes.gltf": "72eb47cbad235dbe7d18eba0b3f845bdca8da9931789a961384781816bfd4ba2",
            "gltf-triangle-modes.glb": "58240f775a39189c1f4f75332c003a07f8f50db3931378ec385f6bab9583c945",
        }[basename(args[1])],
        poses: ["front rest", "front animated", "back"],
    } : fixture === "gltf-lines" ? {
        sha256: {
            "gltf-lines.gltf": "c6676b67140f0764b376da3ad4480c696fa312d1c85f934e3376572195873383",
            "gltf-lines.glb": "a37629ad611d00ab98ceb22cfcbd061a6b4158d779809de3f7acb73ced7f439d",
        }[basename(args[1])],
        poses: ["rest", "line morph"],
    } : fixture === "gltf-punctual" ? {
        sha256: {
            "gltf-punctual.gltf": "49d440be03abfcdc00599e073c7f3a3eb279f84adac44512f52987c152894728",
            "gltf-punctual.glb": "e693f28241c5909d170cf0841732e99fdbeda3f7ba3d972115f7533d25a3fae8",
        }[basename(args[1])],
        poses: ["rest", "light sweep"],
    } : fixture === "gltf-cameras" ? {
        sha256: {
            "gltf-cameras.gltf": "95570e66eb22281edb55c7a39033e7f915487487452cc4142a044f58e2a51365",
            "gltf-cameras.glb": "ed01191fcb8c4271bc725b9ee4fb54c523b87e34d88498daa69355a6d8738a2e",
        }[basename(args[1])],
        poses: ["rest", "tracking", "orthographic", "default-aspect perspective"],
    } : fixture === "material-light-room" ? { poses: ["authored Cycles camera"] } :
        fixture === "animation-additive" && basename(args[1]) === "gltf-animation-blend.gltf" ? {
        ...modelFixtures.get("gltf-animation-blend.gltf"),
        poses: ["weighted", "extrapolated", "solo", "rest"],
    } : modelFixtures.get(basename(args[1]));
    if (!model) {
        throw new Error("Expected a pinned model: " + [...modelFixtures.keys()].join(", "));
    }
    if (captureFiles.length % model.poses.length !== 0) {
        throw new Error(`Supply ${model.poses.length} capture paths per device, in pose order`);
    }
    const bytes = await readFile(args[1]);
    if (model.sha256 && createHash("sha256").update(bytes).digest("hex") !== model.sha256) {
        throw new Error("The model does not match the fixture SHA-256");
    }
    assets.set("/model.glb", { mime: "model/gltf-binary", body: bytes });
}
if (modelCapture || objCapture) {
    assets.set("/model-scene.mjs", {
        mime: "text/javascript",
        file: fileURLToPath(new URL("./three-model-scenes.mjs", import.meta.url)),
    });
    assets.set("/three-skin-state.mjs", {
        mime: "text/javascript",
        file: fileURLToPath(new URL("./three-skin-state.mjs", import.meta.url)),
    });
    for (const addon of ["loaders/GLTFLoader.js", "utils/BufferGeometryUtils.js", "utils/SkeletonUtils.js"]) {
        assets.set("/addons/" + addon, { mime: "text/javascript", file: join(threeDirectory, "examples", "jsm", addon) });
    }
    if (fixture === "meshopt") {
        const decoder = "libs/meshopt_decoder.module.js";
        assets.set("/addons/" + decoder, {
            mime: "text/javascript", file: join(threeDirectory, "examples", "jsm", decoder),
        });
    }
    if (fixture === "draco" || fixture === "webp-bath" || fixture === "avif-forest") {
        for (const [addon, mime] of [
            ["loaders/DRACOLoader.js", "text/javascript"],
            ["libs/draco/gltf/draco_wasm_wrapper.js", "text/javascript"],
            ["libs/draco/gltf/draco_decoder.wasm", "application/wasm"],
        ]) {
            assets.set("/addons/" + addon, {
                mime, file: join(threeDirectory, "examples", "jsm", addon),
            });
        }
    }
    if (fixture === "webp-textures") {
        assets.set("/webp-lossless.webp", {
            mime: "image/webp",
            file: fileURLToPath(new URL("./assets/webp-lossless.webp", import.meta.url)),
        });
    }
    if (fixture === "basis-textures") {
        for (const [addon, mime] of [
            ["loaders/KTX2Loader.js", "text/javascript"],
            ["math/ColorSpaces.js", "text/javascript"],
            ["utils/WorkerPool.js", "text/javascript"],
            ["libs/ktx-parse.module.js", "text/javascript"],
            ["libs/zstddec.module.js", "text/javascript"],
            ["libs/basis/basis_transcoder.js", "text/javascript"],
            ["libs/basis/basis_transcoder.wasm", "application/wasm"],
        ]) {
            assets.set("/addons/" + addon, {
                mime, file: join(threeDirectory, "examples", "jsm", addon),
            });
        }
    }
    if (fixture === "fbx-morph" || fixture === "fbx-animation") {
        for (const addon of ["loaders/FBXLoader.js", "libs/fflate.module.js", "curves/NURBSCurve.js", "curves/NURBSUtils.js"]) {
            assets.set("/addons/" + addon, { mime: "text/javascript", file: join(threeDirectory, "examples", "jsm", addon) });
        }
    }
}
const server = createServer(async (request, response) => {
    const asset = assets.get(request.url);
    if (!asset) {
        response.writeHead(404).end();
        return;
    }
    try {
        const body = asset.body ?? await readFile(asset.file);
        const headers = { "Content-Type": asset.mime };
        if (profileCompletedFrames) {
            // Give submillisecond completion samples a high-resolution clock on localhost.
            headers["Cross-Origin-Opener-Policy"] = "same-origin";
            headers["Cross-Origin-Embedder-Policy"] = "require-corp";
        }
        response.writeHead(200, headers).end(body);
    } catch (error) {
        response.writeHead(500).end(error.message);
    }
});

/**
 * @brief Decode the tightly packed PPM emitted by the native image-test runner.
 * @param {string} filename Native comparison capture.
 * @return {Promise<{width: number, height: number, pixels: Buffer}>} RGB image.
 */
async function ReadPpm(filename) {
    const file = await readFile(filename);
    const header = /^P6\n(\d+) (\d+)\n255\n/.exec(file.subarray(0, 64).toString("ascii"));
    if (!header) {
        throw new Error("Unsupported PPM header: " + filename);
    }
    const width = Number(header[1]);
    const height = Number(header[2]);
    const pixels = file.subarray(header[0].length);
    if (width * height * 3 !== pixels.length) {
        throw new Error("Unexpected PPM byte count: " + filename);
    }
    return { width, height, pixels };
}

/**
 * @brief Compare normalized depths using the precision of each cell's storage layout.
 * @param {{width: number, height: number, pixels: number[]}} reference Browser capture.
 * @param {{width: number, height: number, pixels: Buffer}} sample Native capture.
 * @return {{errors: number[], failed: boolean}} Worst errors by layout and acceptance status.
 */
function CompareMeshDepth(reference, sample) {
    if (reference.width !== 192 || reference.height !== 128 ||
        sample.width !== reference.width || sample.height !== reference.height) {
        throw new Error("The depth material contact sheets have different dimensions");
    }
    const errors = [0, 0, 0, 0];
    const limits = [1 / 255 + 1e-7, 1 / (256 * 255) + 2e-7, 6e-7, 6e-7];
    const unpack = [
        (r, g, b) => (r + g + b) / (3 * 255),
        (r, g) => r / 256 + g / (256 * 255),
        (r, g, b) => r / 256 + g / 65536 + b / (65536 * 255),
        (r, g, b, a) => r / 256 + g / 65536 + b / 16777216 + a / (16777216 * 255),
    ];
    const colorHeight = sample.height / 2;
    const alphaOffset = colorHeight * sample.width * 3;
    let wrongBytes = false;
    for (let y = 0; y < colorHeight; ++y) {
        for (let x = 0; x < sample.width; ++x) {
            const packing = Math.floor(x / 48);
            const offset = (y * sample.width + x) * 3;
            const actual = sample.pixels.slice(offset, offset + 3);
            const expected = reference.pixels.slice(offset, offset + 3);
            const actualAlpha = sample.pixels[alphaOffset + offset];
            const expectedAlpha = reference.pixels[alphaOffset + offset];
            const distance = Math.abs(unpack[packing](...actual, actualAlpha) -
                unpack[packing](...expected, expectedAlpha));
            errors[packing] = Math.max(errors[packing], distance);
            if ((packing !== 3 && Math.abs(actualAlpha - expectedAlpha) > 1) ||
                (y < 32 && actual.some((byte, channel) => Math.abs(byte - expected[channel]) > 1))) {
                wrongBytes = true;
            }
        }
    }
    return { errors, failed: wrongBytes ||
        errors.some((error, packing) => error > limits[packing]) };
}

/**
 * @brief Compare RGB values and allow a small allowance for API raster edges and rounding.
 * @param {{width: number, height: number, pixels: number[]}} reference Three.js capture.
 * @param {{width: number, height: number, pixels: Buffer}} sample NXR capture.
 * @param {number[]} bounds Region in top-left coordinates as [x0, y0, x1, y1].
 * @param {function(number): boolean} include Test whether an RGB byte offset belongs to the region.
 * @return {{meanError: number, outlierPercent: number, maxChannelError: number}} RGB error in byte units.
 */
function Compare(reference, sample, bounds = [0, 0, sample.width, sample.height], include = () => true) {
    if (sample.width !== reference.width || sample.height !== reference.height) {
        throw new Error("The comparison images have different dimensions");
    }
    let absoluteError = 0;
    let outliers = 0;
    let pixelCount = 0;
    let maxChannelError = 0;
    const [x0, y0, x1, y1] = bounds;
    for (let y = y0; y < y1; ++y) {
        for (let x = x0; x < x1; ++x) {
            const i = (y * sample.width + x) * 3;
            if (!include(i)) {
                continue;
            }
            ++pixelCount;
            const red = Math.abs(reference.pixels[i] - sample.pixels[i]);
            const green = Math.abs(reference.pixels[i + 1] - sample.pixels[i + 1]);
            const blue = Math.abs(reference.pixels[i + 2] - sample.pixels[i + 2]);
            absoluteError += red + green + blue;
            const largest = Math.max(red, green, blue);
            maxChannelError = Math.max(maxChannelError, largest);
            if (largest > 8) {
                ++outliers;
            }
        }
    }
    if (pixelCount === 0) {
        throw new Error("The comparison mask has no pixels");
    }
    return {
        meanError: absoluteError / (pixelCount * 3),
        outlierPercent: 100 * outliers / pixelCount,
        maxChannelError,
    };
}

/**
 * @brief Check one-pixel coverage changes at the rotated orthographic silhouettes.
 * @param {object} reference Software WebGL capture.
 * @param {object} sample Native GPU capture of the same shot.
 * @return {object} Largest stable color error and count of local coverage changes.
 */
function CompareCameraEdges(reference, sample) {
    const { width, height } = sample;
    const matches = (a, i, b, j) => [0, 1, 2].every(channel =>
        Math.abs(a.pixels[i + channel] - b.pixels[j + channel]) <= 1);
    let changed = 0;
    const stable = Compare(reference, sample, undefined, offset => {
        if (matches(reference, offset, sample, offset)) return true;
        const x = (offset / 3) % width;
        const y = Math.floor(offset / (3 * width));
        let nativeColorInReference = false;
        let referenceColorInNative = false;
        // A raster tie can switch which surface covers this pixel. Both colors must still
        // occur in the matching driver's neighborhood so interior changes count as errors.
        for (let row = Math.max(0, y - 1); row <= Math.min(height - 1, y + 1); ++row) {
            for (let column = Math.max(0, x - 1); column <= Math.min(width - 1, x + 1); ++column) {
                const neighbor = (row * width + column) * 3;
                nativeColorInReference ||= matches(reference, neighbor, sample, offset);
                referenceColorInNative ||= matches(sample, neighbor, reference, offset);
            }
        }
        if (nativeColorInReference && referenceColorInNative) {
            ++changed;
            return false;
        }
        return true;
    });
    return { stable: stable.maxChannelError, changed };
}

/**
 * @brief Compare the local occlusion level when the stock driver's spiral phases differ.
 * @param {object} reference Stock WebGL capture.
 * @param {object} sample Native capture at the same size.
 * @param {number[]} bounds Axis-aligned region in top-left coordinates.
 * @return {number} Mean absolute difference of the 8×8 block averages, in byte units.
 */
function CompareSaoDensity(reference, sample, [x0, y0, x1, y1]) {
    const blockSize = 8;
    let error = 0;
    let blocks = 0;
    for (let y = y0; y < y1; y += blockSize) {
        for (let x = x0; x < x1; x += blockSize) {
            let difference = 0;
            for (let row = y; row < y + blockSize; ++row) {
                for (let column = x; column < x + blockSize; ++column) {
                    const offset = (row * sample.width + column) * 3;
                    difference += reference.pixels[offset] - sample.pixels[offset];
                }
            }
            error += Math.abs(difference);
            ++blocks;
        }
    }
    return error / (blocks * blockSize ** 2);
}

/**
 * @brief Accept only unambiguous pixels in the nearest-filter cube fixture.
 * @param {number} offset Byte offset of a top-down RGB pixel.
 * @return {boolean} True outside the fixed-point rounding interval of a face or texel boundary.
 */
function StableCubeTexel(offset) {
    const width = 120;
    const height = 80;
    const pixel = offset / 3;
    const row = Math.floor(pixel / width);
    if (Math.floor(row / height) !== 6) return true;

    // Reconstruct the nearest-filter row's camera ray before cube-face projection.
    const normalize = v => {
        const length = Math.hypot(...v);
        return v.map(component => component / length);
    };
    const forward = normalize([0.15, -0.03, -1]);
    const right = normalize([-forward[2], 0, forward[0]]);
    const up = [-right[2] * forward[1],
        right[2] * forward[0] - right[0] * forward[2], right[0] * forward[1]];
    const slope = Math.tan(62 * Math.PI / 360);
    const x = (2 * (pixel % width + 0.5) / width - 1) * slope * width / height;
    const y = (1 - 2 * (row % height + 0.5) / height) * slope;
    const [major, first, second] = forward.map((value, axis) =>
        Math.abs(value + x * right[axis] + y * up[axis])).sort((a, b) => b - a);
    if (major - first < major * 0.0002) return false;
    return [first, second].every(value => {
        const texel = (0.5 + 0.5 * value / major) * 16;
        return Math.abs(texel - Math.round(texel)) >= 0.002;
    });
}

/**
 * @brief Check whether two drivers' Glitch RGB can differ by one achromatic snow value per pixel.
 * @param {object} reference Stock WebGL capture with device-specific sine noise.
 * @param {object} sample Capture using the same distortion and displacement sequence.
 * @param {number[]} bounds Rectangle in the stacked fixture.
 * @return {{mismatched: number, constrained: number, bias: number}} Chroma and brightness metrics.
 */
function CompareGlitchSnow(reference, sample, bounds) {
    const [x0, y0, x1, y1] = bounds;
    const count = (x1 - x0) * (y1 - y0);
    let mismatched = 0;
    let constrained = 0;
    let sum = 0;
    for (let y = y0; y < y1; ++y) {
        for (let x = x0; x < x1; ++x) {
            const offset = 3 * (y * sample.width + x);
            let low = -Infinity;
            let high = Infinity;
            let exact = 0;
            for (let c = 0; c < 3; ++c) {
                const a = reference.pixels[offset + c];
                const b = sample.pixels[offset + c];
                const difference = b - a;
                // An unclipped lane constrains the snow delta to one code of rounding.
                // Saturation keeps only the corresponding side of the interval.
                if (a < 255) low = Math.max(low, difference - 1);
                if (b < 255) high = Math.min(high, difference + 1);
                if (a < 255 && b < 255) ++exact;
                sum += difference;
            }
            if (low > high) ++mismatched;
            if (exact >= 2) ++constrained;
        }
    }
    return { mismatched, constrained: 100 * constrained / count, bias: Math.abs(sum) / (3 * count) };
}

/**
 * @brief Measure OBJ line and sprite coverage while accounting for two one-pixel endpoint ties.
 * @param {object} reference Browser RGB capture of the pinned mixed-topology fixture.
 * @param {object} sample Native RGB capture of that same fixture.
 * @return {{body: number, sprites: number, endpoints: number}} Maximum error in RGB byte units.
 */
function CompareObjPrimitives(reference, sample) {
    // The last two aliased endpoints can include the final pixel on one WebGL implementation.
    // Each candidate must match either the background or its own adjacent line texel.
    const endpoints = [[102, 15, 102, 16], [69, 50, 68, 50]];
    const offset = (x, y) => (y * sample.width + x) * 3;
    const excluded = new Set(endpoints.map(([x, y]) => offset(x, y)));
    const spriteBounds = [9, 68, 102, 80];
    const body = Compare(reference, sample, undefined, i => {
        const x = i / 3 % sample.width;
        const y = Math.floor(i / (3 * sample.width));
        const spriteArea = x >= spriteBounds[0] && x < spriteBounds[2] &&
            y >= spriteBounds[1] && y < spriteBounds[3];
        return !excluded.has(i) && !spriteArea;
    });
    const sprites = Compare(reference, sample, spriteBounds);
    const error = (image, at, target) => Math.max(...[0, 1, 2].map(c =>
        Math.abs(image.pixels[at + c] - image.pixels[target + c])));
    let endpointError = 0;
    for (const [x, y, innerX, innerY] of endpoints) {
        const at = offset(x, y);
        const inner = offset(innerX, innerY);
        for (const image of [reference, sample]) {
            endpointError = Math.max(endpointError, Math.min(error(image, at, 0), error(image, at, inner)));
        }
    }
    return { body: body.maxChannelError, sprites: sprites.maxChannelError, endpoints: endpointError };
}

/** @brief Keep the double-DPR line's sample-centered edges out of the ordinary RGB comparison. */
function OutsideWideLineEdges(offset, width) {
    const pixel = offset / 3;
    const x = pixel % width;
    const y = Math.floor(pixel / width);
    return !(x >= 16 && ((y === 110 && x < 56) || (y === 129 && x < 54)));
}

/** @brief Compare both edges with one fill rule for the entire horizontal stroke. */
function CompareWideLineEdges(reference, sample) {
    const at = (image, x, y) => {
        const offset = (y * image.width + x) * 3;
        return image.pixels.slice(offset, offset + 3);
    };
    const error = (a, b) => Math.max(...Array.from(a, (c, i) => Math.abs(c - b[i])));
    const clear = [12, 20, 28];
    let same = 0;
    let reversed = 0;
    for (let x = 16; x < 54; ++x) {
        const referenceTop = at(reference, x, 110);
        const referenceBottom = at(reference, x, 129);
        const sampleTop = at(sample, x, 110);
        const sampleBottom = at(sample, x, 129);
        same = Math.max(same, error(referenceTop, sampleTop), error(referenceBottom, sampleBottom));
        reversed = Math.max(reversed, error(referenceTop, sampleBottom), error(referenceBottom, sampleTop));
    }
    // The diagonal overlaps the lower edge in these two columns. Its visible color is
    // compared normally there. Verify the upper edge against the authored linear gradient.
    for (const image of [reference, sample]) {
        const coversTop = error(at(image, 16, 110), clear) > 1;
        for (let x = 54; x < 56; ++x) {
            const t = (x + 0.5 - 16) / 40;
            const ink = [1 - 0.875 * t, 0.25 + 0.75 * t, 0.875 * t].map(c => Math.round(c * 255));
            const cornerError = error(at(image, x, 110), coversTop ? ink : clear);
            same = Math.max(same, cornerError);
            reversed = Math.max(reversed, cornerError);
        }
    }
    return Math.min(same, reversed);
}

/** @brief Compare the signed RGB change when only the morph weight varies at a fixed pose. */
function CompareMorph(before, after, nativeBefore, nativeAfter) {
    const delta = (first, second) => ({
        width: second.width, height: second.height,
        pixels: Int16Array.from(second.pixels, (value, i) => value - first.pixels[i]),
    });
    const reference = delta(before, after);
    const sample = delta(nativeBefore, nativeAfter);
    const changed = (image, i) => Math.max(
        Math.abs(image.pixels[i]), Math.abs(image.pixels[i + 1]), Math.abs(image.pixels[i + 2])) > 2;
    // Include changed pixels from either device so deviations outside the reference shape also count.
    return Compare(reference, sample, undefined, (i) => changed(reference, i) || changed(sample, i));
}

/**
 * @brief Store a reference capture in the same format as the native runner.
 */
async function WritePpm(filename, reference) {
    const header = Buffer.from(`P6\n${reference.width} ${reference.height}\n255\n`);
    await writeFile(filename, Buffer.concat([header, Buffer.from(reference.pixels)]));
}

/**
 * @brief Render every pinned pose and verify that the animation and optional morph change the image.
 */
async function ReferenceFrames(page) {
    if (officialKind) {
        return ReferenceOfficialFrames(page, officialKind, officialBenchmark);
    }
    if (cubeFixture) {
        const result = await page.evaluate(async ({ environment, measure }) => {
            const { CaptureCubeCamera, CaptureCubeEnvironment } = await import("/cube-camera.mjs");
            return environment ? CaptureCubeEnvironment(measure) : { frames: CaptureCubeCamera() };
        }, { environment: fixture === "cube-environment", measure: cubeEnvironmentBenchmark });
        if (result.timing) {
            console.log("Three.js r187 Cube PMREM 32px 384x128 capture + render + readback " +
                `p50 ${result.timing.p50.toFixed(3)} ms, p95 ${result.timing.p95.toFixed(3)} ms from 24 frames`);
        }
        return result.frames;
    }
    if (fixture === "rect-area-light") {
        return [await page.evaluate(async () => {
            const { CaptureRectAreaLights } = await import("/rect-area.mjs");
            return CaptureRectAreaLights();
        })];
    }
    if (denseMorphBenchmark) {
        const frame = await page.evaluate(async profile => {
            const { BenchmarkDenseMorphs } = await import("/scene.mjs");
            return BenchmarkDenseMorphs(profile);
        }, denseMorphProfile);
        if (frame.revision !== "187") throw new Error("The performance test requires Three.js r187");
        console.log(`Three.js r${frame.revision} dense Morph ${frame.count} placements, ${frame.calls} `
            + `draws, ${frame.width}x${frame.height} render + readback p50 ${frame.p50.toFixed(3)} ms`);
        if (denseMorphProfile) {
            console.log(`  WebGL render submission p50 ${frame.submit.toFixed(3)} ms`);
            console.log(`  WebGL completion p50 ${frame.complete.toFixed(3)} ms`);
            console.log(frame.gpu === null ? "  WebGL GPU render p50 unavailable"
                : `  WebGL GPU render p50 ${frame.gpu.toFixed(3)} ms from ${frame.gpuSamples} samples`);
            console.log(`Update to GPU completion p50 ${frame.frameP50.toFixed(3)} ms, p95 `
                + `${frame.frameP95.toFixed(3)} ms (100 frames)`);
        }
        return [frame];
    }
    if (morphCullingBenchmark) {
        const frame = await page.evaluate(async () => {
            const { BenchmarkMorphCulling } = await import("/scene.mjs");
            return BenchmarkMorphCulling();
        });
        if (frame.revision !== "187") throw new Error("The performance test requires Three.js r187");
        console.log(`Three.js r${frame.revision} animated instances at ${frame.width}x${frame.height}, `
            + `render + readback p50 ${frame.p50[0].toFixed(3)} ms for ${frame.count}, `
            + `${frame.p50[1].toFixed(3)} ms for ${frame.visible} manually selected`);
        return [frame];
    }
    if (drawRangeBenchmark) {
        const timing = await page.evaluate(async options => {
            const { BenchmarkDrawRange } = await import("/scene.mjs");
            return BenchmarkDrawRange(options);
        }, { sparse: pointCullingBenchmark,
             capture: pointCullingBenchmark && (!!referenceOutput || captureFiles.length > 0) });
        if (timing.revision !== "187") throw new Error("The performance test requires Three.js r187");
        console.log(`Three.js r${timing.revision} ${pointCullingBenchmark ? "sparse " : ""}point cloud at ${timing.width}x${timing.height}, render + readback p50 `
            + `${timing.p50[0].toFixed(3)} ms for ${timing.count}, `
            + `${timing.p50[1].toFixed(3)} ms for ${timing.selected} selected from the same buffer`);
        return timing.frame ? [timing.frame] : [];
    }
    if (hdrEnvironmentBenchmark) {
        const result = await page.evaluate(async ({ capture, background }) => {
            const { BenchmarkHdrEnvironment } = await import("/hdr-environment.mjs");
            return BenchmarkHdrEnvironment(capture, background);
        }, { capture: !!referenceOutput || captureFiles.length > 0, background: hdrBackground });
        if (result.revision !== "187") throw new Error("The HDR benchmark requires Three.js r187");
        for (const { width, height, frameP50, frameP95 } of result.timings) {
            console.log(`Three.js r${result.revision} HDR environment${hdrBackground ? " with sky" : ""} at ${width}x${height}\n`
                + `  Update to GPU completion p50 ${frameP50.toFixed(3)} ms, p95 `
                + `${frameP95.toFixed(3)} ms (${result.samples} frames)`);
        }
        return result.frame ? [result.frame] : [];
    }
    if (glassBenchmark) {
        const timing = await page.evaluate(async ({ lighting, capture }) => {
            const { BenchmarkGlass } = await import("/scene.mjs");
            return BenchmarkGlass(lighting, capture);
        }, { lighting: glassBenchmarkLighting, capture: !!referenceOutput || captureFiles.length > 0 });
        if (timing.revision !== "187") throw new Error("The glass benchmark requires Three.js r187");
        console.log(`Three.js r${timing.revision} ${glassBenchmarkLighting ? "lit " : ""}glass at `
            + `${timing.width}x${timing.height}, `
            + `${timing.samples} samples per mode`);
        for (const { name, cpuSubmit, gpuRender, frameP50, frameP95 } of timing.timings) {
            const cpu = cpuSubmit ? `${cpuSubmit.toFixed(3)} ms` : "below browser clock resolution";
            const gpu = gpuRender === null ? "unavailable" : `${gpuRender.toFixed(3)} ms`;
            console.log(`${name}\n  CPU submit p50 ${cpu}\n  GPU render p50 ${gpu}`);
            console.log(`  Update to GPU completion p50 ${frameP50.toFixed(3)} ms, p95 `
                + `${frameP95.toFixed(3)} ms (${timing.frameSamples} frames)`);
        }
        return timing.frame ? [timing.frame] : [];
    }
    if (wideLinesBenchmark) {
        const timing = await page.evaluate(async options => {
            const { BenchmarkWideLines } = await import("/wide-lines-bench.mjs");
            return BenchmarkWideLines(options);
        }, { spread: wideLineCullBenchmark, gpu: wideLineGpuBenchmark,
             dashed: wideLineGpuDashedBenchmark, worldBands: worldLineBands, capture: !!referenceOutput });
        if (timing.revision !== "187") throw new Error("The performance test requires Three.js r187");
        const scene = worldLineBands ? `world solid (${worldLineBands} bands)` :
            wideLineCullBenchmark ? "spatial screen solid" :
            wideLineGpuDashedBenchmark ? "screen dashed" : "screen solid";
        const metric = wideLineGpuBenchmark ? "canvas GPU draw" : "render + readback";
        console.log(`Three.js r${timing.revision}, ${timing.count} ${scene} segments at `
            + `${timing.width}x${timing.height}, ${metric} p50 ${timing.p50.toFixed(3)} ms, `
            + `p90 ${timing.p90.toFixed(3)} ms, ${timing.samples} samples`);
        if (timing.profile) {
            const { cpuSubmit, gpuRender } = timing.profile;
            const cpu = cpuSubmit ? `${cpuSubmit.toFixed(3)} ms` : "below browser clock resolution";
            const gpu = gpuRender === null ? "unavailable" : `${gpuRender.toFixed(3)} ms`;
            console.log(`  CPU submit p50 ${cpu}, GPU render p50 ${gpu}`);
        }
        return timing.base64 ?
            [{ width: timing.width, height: timing.height, pixels: Buffer.from(timing.base64, "base64") }] : [];
    }
    if (objCapture) {
        const { base64, ...frame } = await page.evaluate(async kind => {
            const { CaptureObj } = await import("/model-scene.mjs");
            return CaptureObj(kind);
        }, objKind);
        return [{ ...frame, pixels: Buffer.from(base64, "base64") }];
    }
    if (!model) {
        const input = sharedPostInput
            ? { width: sharedPostInput.width, height: sharedPostInput.height } : null;
        return [await page.evaluate(async ({ scene, input, saoPixelCenter, stockGtao, stockSsr }) => {
            // Await the module graph directly so a missing fixture reports its failing URL.
            await import("/scene.mjs");
            if (input) {
                const response = await fetch("/postprocess-input");
                if (!response.ok) throw new Error("Could not load the shared post-process input");
                input.pixels = new Uint8Array(await response.arrayBuffer());
            }
            return window.CaptureThreeReference(scene, input, saoPixelCenter, stockGtao, stockSsr);
        }, { scene: fixture, input, saoPixelCenter, stockGtao, stockSsr })];
    }
    if (fixtureCaptures.has(fixture)) {
        const setting = fixture === "material-light-room" ? materialLightBenchmark :
            fixture === "draco" ? compareSkinState : khronosCorrection;
        const frames = await page.evaluate(async ({ capture, setting }) => {
            const scenes = await import("/model-scene.mjs");
            return scenes[capture](setting);
        }, { capture: fixtureCaptures.get(fixture), setting });
        if (materialLightBenchmark) {
            const { frameP50, frameP95 } = frames[0].timing;
            console.log(`Update to GPU completion p50 ${frameP50.toFixed(3)} ms, p95 `
                + `${frameP95.toFixed(3)} ms (100 frames)`);
        }
        if (khronosUv) {
            console.log("Reference UV rotation: Khronos matrix applied to Three.js r187");
        }
        if (fixture === "gltf-lines") {
            console.log(khronosCorrection ? "Reference line mask: glTF cutoff uploaded to r187"
                                         : "Reference line mask: stock r187");
        }
        const decoded = frames.map(({ base64, ...frame }) => ({ ...frame, pixels: Buffer.from(base64, "base64") }));
        if (fixture === "fbx-morph" || fixture === "fbx-animation") {
            for (let pose = 1; pose < decoded.length; ++pose) {
                const delta = Compare(decoded[pose - 1], decoded[pose]);
                if (delta.meanError < 1) {
                    throw new Error("The pinned FBX fixture did not differentiate the three poses");
                }
            }
        }
        return decoded;
    }
    if (fixture === "dragon") {
        const result = await page.evaluate(async (stress) => {
            const { CaptureDragon } = await import("/model-scene.mjs");
            return CaptureDragon(stress);
        }, dragonStress);
        const decode = ({ base64, ...frame }) => ({ ...frame, pixels: Buffer.from(base64, "base64") });
        return { frames: result.frames.map(decode), regions: decode(result.regions) };
    }
    const result = await page.evaluate(async ({ fixture, captureSkin }) => {
        const { CaptureModel } = await import("/model-scene.mjs");
        return CaptureModel(fixture, captureSkin);
    }, { fixture: model, captureSkin: compareSkinState });
    const frames = result.frames.map(({ base64, ...frame }) => ({ ...frame, pixels: Buffer.from(base64, "base64") }));
    if (model.unlit) {
        console.log(`${basename(args[1])}: ${result.textured} textured unlit meshes`);
        return frames;
    }
    console.log(`${basename(args[1])}, ${model.clip}: ${result.jointCounts.length} skinned meshes (${result.jointCounts.join(", ")} joints), `
        + `${result.materials} PBR materials, ${result.textured} with base color and normal maps, ${result.physical} with checked physical extensions`);
    for (let index = 1; index < frames.length; ++index) {
        const difference = Compare(frames[index - 1], frames[index]);
        if (difference.meanError < 0.01) {
            throw new Error("Animation or morph did not change the expected pose image");
        }
        console.log(`Pose ${index - 1} to ${index}: mean RGB delta ${difference.meanError.toFixed(4)}/255`);
    }
    return frames;
}

server.listen(0, "127.0.0.1");
await once(server, "listening");
let browser;
try {
    const browserEnvironment = { ...process.env };
    if (referenceAngle === "swiftshader") {
        // Native Vulkan captures may select MoltenVK or another ICD in the same test invocation.
        // Let Chromium load its bundled software driver independently of that selection.
        delete browserEnvironment.VK_DRIVER_FILES;
        delete browserEnvironment.VK_ADD_DRIVER_FILES;
        delete browserEnvironment.VK_ICD_FILENAMES;
    }
    browser = await chromium.launch({
        executablePath: process.env.NXR_CHROMIUM,
        env: browserEnvironment,
        headless: true,
        args: [
            "--use-gl=angle",
            "--use-angle=" + referenceAngle,
            ...(referenceAngle === "swiftshader" ? ["--enable-unsafe-swiftshader"] : []),
        ],
    });
    const page = await browser.newPage();
    await page.goto("http://127.0.0.1:" + server.address().port + "/");
    // Record the actual driver so a browser fallback cannot silently change the baseline.
    const driver = await page.evaluate(() => {
        const gl = document.createElement("canvas").getContext("webgl2");
        const info = gl?.getExtension("WEBGL_debug_renderer_info");
        const renderer = info ? gl.getParameter(info.UNMASKED_RENDERER_WEBGL) : "";
        gl?.getExtension("WEBGL_lose_context")?.loseContext();
        return renderer;
    });
    const expectedDriver = referenceAngle === "metal" ? /ANGLE Metal Renderer/i :
        referenceAngle === "d3d11" ? /Direct3D11|D3D11/i : /SwiftShader/i;
    if (!expectedDriver.test(driver) ||
        (referenceAngle === "d3d11" && /WARP|Basic Render Driver|SwiftShader/i.test(driver))) {
        throw new Error(`Requested WebGL ${referenceAngle}, observed ${driver || "no identifiable renderer"}`);
    }
    console.log("Reference WebGL renderer: " + driver);
    if (fixture === "sao") {
        console.log(saoPixelCenter ? "Reference SAO phase uses exact pixel centers" : "Reference SAO uses stock shader");
    }
    if (fixture === "gtao") {
        console.log(stockGtao ? "Reference GTAO uses seeded Three.js denoise noise"
                             : "Reference GTAO uses the native denoise phase texture");
    }
    if (fixture === "ssr") {
        console.log(stockSsr ? "Reference SSR uses the default 16-bit depth attachment"
                            : "Reference SSR uses a 32-bit float depth attachment");
    }
    const result = await ReferenceFrames(page);
    const frames = result.frames ?? result;
    if (["glitch", "transition", "mask", "save-pass", "ssao", "sao", "gtao", "ssr",
        "planar-reflection", "depth-mirror", "shader-pass"].includes(fixture) &&
        frames[0].revision !== "187") {
        throw new Error("This capture requires the Three.js r187 reference");
    }
    const regions = result.regions;
    if (fixture === "normal-tangent-ibl") {
        const frontX = basename(args[1]) === "NormalTangentMirrorTest.glb" ? 390 : 448;
        for (const [side, frame] of frames.entries()) {
            // The upper and lower halves of the first metallic normal-mapped cell reflect
            // different colors. The rear view reverses the horizon on the concave surface.
            const x = side === 0 ? frontX : frame.width - 1 - frontX;
            const upper = frame.pixels[(62 * frame.width + x) * 3 + 1];
            const lower = frame.pixels[(84 * frame.width + x) * 3 + 1];
            if ((upper - lower) * (side === 0 ? 1 : -1) < 32) {
                throw new Error("The Three.js reference did not reflect the expected horizon");
            }
        }
    }
    if (fixture === "msaa") {
        const { single, resolved, pattern } = CompareMsaaRaster(frames[0]);
        console.log(`  Reference coverage: max ${single}/255 single, ${resolved}/255 resolved (${pattern})`);
        if (single > 1 || resolved > 1) {
            process.exitCode = 1;
        }
    }
    // Save the reference for pixel-level investigation when requested.
    if (referenceOutput) {
        for (const [index, reference] of frames.entries()) {
            const name = model || cubeFixture
                ? join(dirname(referenceOutput), `${basename(referenceOutput, extname(referenceOutput))}-${index}.ppm`)
                : referenceOutput;
            await WritePpm(name, reference);
        }
        if (regions) {
            const name = basename(referenceOutput, extname(referenceOutput));
            await WritePpm(join(dirname(referenceOutput), name + "-regions.ppm"), regions);
        }
    }

    // In byte units, preserve both the frame-wide color and the silhouettes of individual objects.
    const maxMeanError = 0.35;
    const maxOutlierPercent = 0.5;
    // Even on uniform input, the two stock WebGL drivers differ slightly at dot and diamond
    // edges. Keep the stricter default for the matched GPU and for native-to-native deltas.
    const softwareHalftone = fixture === "halftone-flat" && referenceAngle === "swiftshader";
    const softwareGlitch = fixture === "glitch" && referenceAngle === "swiftshader";
    const sampleAA = fixture === "ssaa" || fixture === "taa";
    const softwareSsaa = sampleAA && referenceAngle === "swiftshader";
    const softwareCube = fixture === "cube-texture" && referenceAngle === "swiftshader";
    const softwareSsr = fixture === "ssr" && referenceAngle === "swiftshader";
    const matcap = fixture === "matcap" || fixture === "matcap-ortho";
    const toon = fixture === "toon";
    const fullImageLimit = ["mask", "save-pass", "clipping-planes", "material-clipping", "draw-range",
        "point-culling-bench", "morph-culling-bench", "dense-morph-bench", "basic-maps", "gltf-variants"
    ].includes(fixture) ? [0, 0] :
        ["animation-blend", "animation-additive"].includes(fixture) ?
            (referenceAngle === "metal" ? [0, 0] : [0.045, 0.05]) :
        ["scene-override", "material-groups", "morph-colors", "instance-morphs"].includes(fixture) ? [0.25, 0] :
        fixture === "sprites" ? [0.025, 0.05] :
        fixture === "shadow-material" ? [0.05, 0] :
        fixture === "wireframe" ? [0.025, 0.05] :
        matcap ? [0.03, 0.06] :
        toon ? [0.04, 0.06] :
        fixture === "lambert" ? [0.12, 0.12] :
        ["classic-environment", "basic-environment"].includes(fixture) ? [0.06, 0.12] :
        fixture === "hemisphere" ? [0.08, 0.12] :
        fixture === "light-probe" ? [0.04, 0.08] :
        fixture.startsWith("fog-") ? [0.08, 0.12] :
        fixture === "punctual-decay" ? [0.06, 0.07] :
        fixture === "rect-area-light" ? [0.02, 0] :
        fixture === "normal-tangent" ? (referenceAngle === "metal" ? [0.08, 0.16] : [0.12, 0.25]) :
        fixture === "rough-diffuse" ? [0.08, 0] :
        fixture === "webp-textures" ? [referenceAngle === "metal" ? 0.015 : 0.05, 0] :
        fixture === "webp-bath" && referenceAngle === "metal" ? [0.035, 0.12] :
        fixture === "wide-lines-aa" ? [0.10, 0.15] :
        softwareHalftone ? [0.25, 1.15] :
        softwareCube ? [0.06, 0.10] :
        fixture === "cube-texture" ? [0.01, 0] :
        softwareSsaa ? [0.06, 0.6] :
        // Raw WebGL sky and the shared radiance atlas use different cube resolutions.
        // Limit the full-frame error to half a display code and tighten the outlier budget.
        hdrBackground ? [0.5, 0.1] :
        stockGtao ? [0.35, 1.0] : [maxMeanError, maxOutlierPercent];
    // Measure each lit object independently so background pixels cannot mask a material regression.
    const litRegions = [
        ["alpha blending", [107, 20, 214, 57]],
        ["metallic-roughness and IOR", [61, 63, 150, 137]],
        ["Phong", [173, 60, 254, 141]],
        ["UV-derived tangents", [73, 151, 141, 187]],
        ["vertex tangents", [177, 153, 252, 187]],
        ["object-space normals", [76, 187, 141, 220]],
        ["bump and displacement", [175, 187, 261, 230]],
    ];
    const lambertRegions = [
        ["textured Lambert and baked light", [60, 56, 155, 151]],
        ["flat Lambert", [167, 56, 263, 151]],
        ["green-channel alpha cutout", [61, 157, 151, 194]],
        ["textured alpha blending", [170, 157, 261, 194]],
    ];
    const classicEnvironmentRegions = [
        ["Lambert multiply", [29, 36, 111, 110]],
        ["Phong rotated sRGB mix", [119, 36, 201, 110]],
        ["Lambert additive refraction", [209, 36, 291, 110]],
        ["Lambert scene IBL and AO", [29, 130, 111, 204]],
        ["Phong scene IBL", [119, 130, 201, 204]],
        ["zero-reflectivity override", [209, 130, 291, 204]],
    ];
    const basicEnvironmentRegions = [
        ["Basic multiply", [29, 36, 111, 110]],
        ["Basic rotated sRGB mix", [119, 36, 201, 110]],
        ["Basic additive refraction", [209, 36, 291, 110]],
        ["Basic backface refraction", [29, 130, 111, 204]],
        ["Basic split transparent faces", [119, 130, 201, 204]],
        ["Basic zero strength", [209, 130, 291, 204]],
    ];
    const hemisphereRegions = [
        ["Phong UV1 bake and UV2 occlusion", [29, 36, 111, 110]],
        ["Phong occlusion disabled", [119, 36, 201, 110]],
        ["Phong flat shading and bake disabled", [209, 36, 291, 110]],
        ["Lambert hemisphere lighting", [29, 130, 111, 204]],
        ["dielectric hemisphere lighting", [119, 130, 201, 204]],
        ["metal direct specular control", [209, 130, 291, 204]],
    ];
    const probeRegions = [
        ["Lambert probe irradiance", [28, 34, 111, 109]],
        ["Probe, baked light and AO", [118, 34, 201, 109]],
        ["Probe with Phong direct specular", [208, 34, 295, 109]],
        ["Probe with PBR diffuse response", [28, 130, 111, 210]],
        ["Metal direct specular control", [118, 130, 201, 210]],
        ["Unlit control", [208, 130, 295, 210]],
    ];
    const fogRegions = [
        ["tilted basic panel", [20, 45, 108, 104]],
        ["fogged Lambert", [121, 45, 199, 104]],
        ["transparent Phong over fogged background", [214, 45, 302, 110]],
        ["point interior", [58, 160, 71, 173]],
        ["fogged dielectric PBR", [121, 138, 199, 198]],
        ["per-material fog opt-out", [214, 138, 302, 198]],
    ];
    const decayRegions = [
        ["point decay zero", [0, 0, 96, 72]],
        ["point fractional decay with cutoff", [96, 0, 192, 72]],
        ["point inverse-square", [192, 0, 288, 72]],
        ["point steep falloff with cutoff", [288, 0, 384, 72]],
        ["spot hard cone and decay zero", [0, 72, 96, 144]],
        ["spot penumbra and fractional decay", [96, 72, 192, 144]],
        ["spot penumbra and inverse-square", [192, 72, 288, 144]],
        ["spot cutoff and steep falloff", [288, 72, 384, 144]],
    ];
    const dragonRegions = [
        ["dragon", [255, 0, 0]],
        ["cloth", [0, 255, 0]],
        ["background", [0, 0, 0]],
        ...(dragonStress ? [["polished metal", [0, 0, 255]], ["rough metal", [255, 255, 0]]] : []),
    ];
    const frostedRegions = [
        ["clear glass", [90, 69, 147, 110]],
        ["roughness 0.35", [173, 69, 230, 110]],
        ["roughness 0.65 and absorption", [90, 131, 147, 171]],
        ["low IOR and tilted surface", [173, 131, 230, 171]],
    ];
    const hdrEnvironmentRegions = [
        ["mirror metal", [56, 66, 184, 190]],
        ["rough metal", [192, 66, 320, 190]],
        ["matte dielectric", [328, 66, 456, 190]],
    ];
    const officialRegions = frames => frames.map((frame, index) =>
        [`frame ${frame}`, [0, index * 432, 640, (index + 1) * 432]]);
    const officialExampleRegions = officialKind && officialRegions(OfficialExampleFrames(officialKind));
    const clearcoatRegions = [
        ["bare substrate", [30, 69, 114, 171]],
        ["uniform clearcoat", [138, 69, 222, 171]],
        ["textured clearcoat", [246, 69, 330, 171]],
    ];
    const anisotropyRegions = [
        ["isotropic control", [36, 69, 120, 171]],
        ["uniform brush rotation", [144, 69, 228, 171]],
        ["UV1 direction map with clearcoat", [252, 69, 336, 171]],
        ["normal-map tangent frame", [360, 69, 444, 171]],
    ];
    const iridescenceRegions = [
        ["bare dielectric", [36, 69, 120, 171]],
        ["uniform dielectric film", [144, 69, 228, 171]],
        ["independent UVs, brushed substrate and clearcoat", [252, 69, 336, 171]],
        ["shared scalar texture on metal", [360, 69, 444, 171]],
    ];
    const sheenRegions = [
        ["plain substrate", [36, 69, 120, 171]],
        ["uniform velvet", [144, 69, 228, 171]],
        ["five packed maps below clearcoat", [252, 69, 336, 171]],
        ["shared sRGB color and linear alpha", [360, 69, 444, 171]],
    ];
    const dispersionRegions = [
        // Use the interiors of the projected trapezoids for optical errors. The separate
        // full-frame comparison also checks the pane outlines and opaque backdrop.
        ["ordinary glass", [37, 75, 119, 165]],
        ["three separated wavelengths", [145, 75, 227, 165]],
        ["rough scaled volume", [253, 77, 335, 163]],
        ["mapped transmission and clearcoat", [373, 75, 427, 165]],
    ];
    const toneMappingRegions = ["None", "Linear", "Reinhard", "Cineon", "ACES", "AgX", "Neutral", "Custom"]
        .flatMap((curve, index) => ["sRGB @ 0.75", "Linear @ 1.5"].map((variant, variantIndex) => {
            const top = (index * 2 + variantIndex) * 24;
            return [`${curve}, ${variant}`, [0, top, 320, top + 24]];
        }));
    const gltfUvRegions = [
        ["transformed UV1 alpha", [6, 10, 58, 86]],
        ["independent UV2 emission and UV3 alpha", [70, 10, 122, 86]],
        ["primary UV control", [134, 10, 186, 86]],
    ];
    const unlitAlphaRegions = [
        ["opaque texture alpha", [6, 10, 58, 54]],
        ["mask holes and cutoff equality", [70, 10, 122, 54]],
        ["alpha blend over opaque depth", [134, 10, 186, 54]],
        ["culled back face", [6, 74, 58, 118]],
        ["double-sided back face", [70, 74, 122, 118]],
        ["mirrored front face", [134, 74, 186, 118]],
    ];
    const vertexColorRegions = [
        ["normalized RGB gradient", [7, 11, 57, 54]],
        ["sparse RGBA and texture cutout", [71, 11, 121, 54]],
        ["opaque PBR vertex RGB", [135, 11, 185, 54]],
        ["unlit skinned morph with vertex alpha", [5, 67, 69, 119]],
        ["PBR skinned morph with vertex alpha", [70, 67, 133, 119]],
        ["uncolored geometry", [135, 74, 185, 118]],
    ];
    const afterimageRegions = [0, 2, 4, 8, 11, 15].map((frame, i) =>
        [`frame ${frame}`, [0, i * 64, 96, (i + 1) * 64]]);
    const bokehRegions = [
        ["near defocus", [8, 23, 91, 119]],
        ["focal plane", [96, 31, 164, 102]],
        ["far defocus", [168, 23, 250, 108]],
    ];
    const bloomRegions = [
        ["warm halo", [15, 40, 71, 80]],
        ["point emitter", [73, 24, 92, 48]],
        ["cool halo", [89, 69, 141, 122]],
        ["threshold knee", [153, 38, 246, 129]],
    ];
    const lutRegions = ["ungraded", "cube", "partial strength", "3DL", "image", "stacked"]
        .map((name, index) => [name, [0, 22 * index, 224, 22 * (index + 1)]]);
    const textureRegions = ["base color", "fractional opacity", "replacement with alpha", "stacked"]
        .map((name, index) => [name, [0, 24 * index, 64, 24 * (index + 1)]]);
    const cubeRegions = ["negative Z", "positive X across seam", "positive Y", "negative Y",
        "three-face corner", "zoomed sRGB face", "nearest filter", "face and pass opacity"]
        .map((name, index) => [name, [0, 80 * index, 120, 80 * (index + 1)]]);
    const ellipse = fixture === "halftone-flat" ? "ellipses / multiply" : "ellipses / multiply / scatter";
    const halftoneRegions = ["original", "dots / linear", ellipse,
        "lines / add", "squares / lighter / grayscale", "diamonds / darker", "disabled",
        "grayscale only"].map((name, index) => [name, [0, 64 * index, 192, 64 * (index + 1)]]);
    const glitchRegions = ["original", "burst", "weak", "idle", "next burst", "goWild 1", "goWild 2"]
        .map((name, index) => [name, [0, 48 * index, 96, 48 * (index + 1)]]);
    const transitionRegions = ["from", "crossfade", "wipe one", "wipe two", "to"]
        .map((name, index) => [name, [0, 48 * index, 64, 48 * (index + 1)]]);
    const ssaoRegions = ["perspective", "orthographic"].flatMap((camera, view) =>
        ["composite", "raw", "blur", "depth", "normal"].map((name, output) => {
            const top = (view * 5 + output) * 64;
            return [camera + " " + name, [0, top, 96, top + 64]];
        }));
    const saoRegions = ["perspective", "orthographic"].flatMap((camera, view) =>
        ["composite", "raw", "blur", "normal"].map((name, output) => {
            const top = (view * 4 + output) * 64;
            return [camera + " " + name, [0, top, 96, top + 64]];
        }));
    const gtaoRegions = ["perspective", "orthographic"].flatMap((camera, view) =>
        ["composite", "raw", "denoise", "depth", "normal", "clip box"].map((name, output) => {
            const top = (view * 6 + output) * 64;
            return [camera + " " + name, [0, top, 96, top + 64]];
        }));
    const ssrRegions = ["perspective", "orthographic"].flatMap((camera, view) =>
        ["beauty", "composite", "raw", "blur", "depth", "normal", "half-resolution", "thick hits",
            "selected composite", "selection mask", "bounce seed", "second bounce"]
            .map((name, output) => {
                const top = (view * 12 + output) * 64;
                return [camera + " " + name, [0, top, 96, top + 64]];
            }));
    const planarRegions = ["without mirror", "perspective mirror", "half-resolution tint", "tilted orthographic mirror"]
        .map((name, row) => [name, [0, row * 96, 128, (row + 1) * 96]]);
    const depthMirrorRegions = ["without mirror", "unattenuated", "distance fade", "grazing fade",
        "height cutoff", "half-resolution fade"]
        .map((name, row) => [name, [0, row * 96, 128, (row + 1) * 96]]);
    const shaderPassRegions = ["input", "fragment", "changed uniforms", "custom vertex", "ordered stack"]
        .map((name, row) => [name, [0, row * 64, 96, (row + 1) * 64]]);
    const ssaaRegions = ["one sample", "two samples", "four equal weights", "eight samples",
        "sixteen samples", "thirty-two samples", "perspective eight", "perspective thirty-two"]
        .map((name, index) => [name, [0, 80 * index, 112, 80 * (index + 1)]]);
    const taaRegions = ["two samples and seed", "four samples and seed", "eight samples and seed",
        "sixteen samples and seed", "converged", "retained", "standalone SSAA", "restart"]
        .map((name, index) => [name, [0, 80 * index, 112, 80 * (index + 1)]]);
    const lodRegions = ["initial visibility", "outward threshold", "inward hysteresis", "independent camera",
        "far", "zoom-adjusted selection", "return threshold", "manual", "child layer 31"]
        .map((name, index) => [name, [0, 96 * index, 128, 96 * (index + 1)]]);
    const pointRegions = ["depth and vertex color", "double device pixel ratio",
        "map and alpha map", "perspective size and clipping", "native one-pixel points"]
        .map((name, index) => [name, [0, 128 * index, 128, 128 * (index + 1)]]);
    const wideLineRegions = ["colored round caps and depth", "logical width at double DPR",
        "dash phase and blending", "perspective world width", "orthographic world width",
        "near-plane clipping"].map((name, index) => [name, [0, 96 * index, 128, 96 * (index + 1)]]);
    const wideLineAaRegions = [
        ["solid, round caps and mesh depth", [0, 13, 128, 41]],
        ["quarter-pixel stroke", [0, 45, 128, 51]],
        ["dash ends and opacity", [0, 51, 128, 71]],
        ["world-width stroke", [0, 71, 128, 96]],
    ];
    const gltfPointRegions = [
        ["shared textured points", [11, 1, 69, 12]],
        ["indexed UVs and mask", [11, 13, 94, 24]],
        ["sparse indices, alpha and depth", [17, 46, 77, 57]],
    ];
    const gltfPointMorphRegions = [
        ["masked and textured point morphs", [11, 0, 73, 32]],
        ["linear RGB point morphs", [16, 33, 77, 61]],
        ["triangle sharing the same clip", [77, 39, 96, 68]],
    ];
    const gltfTriangleModeRegions = [
        ["implicit strip and UV1 mask", [1, 1, 58, 44]],
        ["sparse strip and connector parity", [60, 1, 122, 45]],
        ["implicit fan", [1, 44, 56, 90]],
        ["indexed fan, skin and morph", [62, 42, 126, 90]],
    ];
    const roughDiffuseRegions = [
        ["Lambert control", [24, 15, 150, 105]],
        ["uniform EON", [177, 15, 303, 105]],
        ["textured EON", [330, 15, 456, 105]],
        ["height mapping", [24, 135, 150, 225]],
        ["height and EON", [177, 135, 303, 225]],
        ["height, EON and sheen atlas", [330, 135, 456, 225]],
    ];
    const webpRegions = [
        ["lossless and blended", [5, 17, 45, 79]],
        ["lossy and masked", [52, 17, 92, 79]],
        ["linear and sRGB bindings", [99, 17, 139, 79]],
    ];
    const regionsByFixture = new Map([
        ["lit", litRegions], ["lambert", lambertRegions],
        ["classic-environment", classicEnvironmentRegions],
        ["basic-environment", basicEnvironmentRegions],
        ["hemisphere", hemisphereRegions],
        ["light-probe", probeRegions],
        ["fog-linear", fogRegions], ["fog-exp2", fogRegions],
        ["punctual-decay", decayRegions],
        ["frosted", frostedRegions], ["frosted-msaa", frostedRegions],
        ["clearcoat", clearcoatRegions],
        ["anisotropy", anisotropyRegions],
        ["iridescence", iridescenceRegions],
        ["sheen", sheenRegions],
        ["rough-diffuse", roughDiffuseRegions],
        ["webp-textures", webpRegions],
        ["dispersion", dispersionRegions], ["tone-mapping", toneMappingRegions],
        ["afterimage", afterimageRegions],
        ["bokeh", bokehRegions], ["bokeh-ortho", bokehRegions],
        ["unreal-bloom", bloomRegions], ["unreal-bloom-wide", bloomRegions],
        ["lut", lutRegions], ["texture-overlay", textureRegions],
        ["cube-texture", cubeRegions],
        ["halftone", halftoneRegions], ["halftone-flat", halftoneRegions], ["glitch", glitchRegions],
        ["transition", transitionRegions],
        ["ssao", ssaoRegions],
        ["sao", saoRegions],
        ["gtao", gtaoRegions],
        ["ssr", ssrRegions],
        ["planar-reflection", planarRegions],
        ["depth-mirror", depthMirrorRegions],
        ["shader-pass", shaderPassRegions],
        ["ssaa", ssaaRegions],
        ["taa", taaRegions],
        ["lod-layers", lodRegions],
        ["points", pointRegions],
        ["wide-lines", wideLineRegions],
        ["wide-lines-aa", wideLineAaRegions],
        ["gltf-uv", gltfUvRegions], ["unlit-alpha", unlitAlphaRegions],
        ["vertex-colors", vertexColorRegions],
        ["gltf-points", gltfPointRegions],
        ["gltf-point-morph", gltfPointMorphRegions],
        ["gltf-triangle-modes", gltfTriangleModeRegions],
    ]);
    if (compareSkinState) {
        for (const [index, filename] of captureFiles.entries()) {
            const expected = frames[index % frames.length].skin;
            if (typeof expected !== "string") throw new Error("No reference skin state for " + filename);
            const result = CompareSkinState(expected, await readFile(filename + ".skin", "utf8"));
            console.log(`Skin state ${filename}: ${JSON.stringify(result)}`);
        }
    }
    const samples = await Promise.all(captureFiles.map(ReadPpm));
    if (officialKind && !officialBenchmark && process.env.NXR_REFERENCE_SPATIAL_QUALITY === "1") {
        try {
            // Reopen the original page so stateful animations start at the same tick.
            const [high] = await ReferenceOfficialFrames(page, officialKind, false, 2);
            const ticks = OfficialExampleFrames(officialKind);
            const measurements = samples.map((sample, i) => [basename(captureFiles[i], ".ppm"),
                SpatialErrors(high, sample, ticks)]);
            console.log("Official spatial quality " + JSON.stringify({
                frames: ticks, chrome: SpatialErrors(high, frames[0], ticks),
                native: Object.fromEntries(measurements),
            }));
        } catch (error) {
            // Keep independent parity evidence available if the higher-resolution capture failed.
            console.error("Spatial reference unavailable: " + error.message);
        }
    }
    for (const [index, sample] of samples.entries()) {
        const filename = captureFiles[index];
        const reference = frames[index % frames.length];
        if (fixture === "depth-material") {
            const { errors, failed } = CompareMeshDepth(reference, sample);
            console.log(`Three.js r${reference.revision} vs ${filename}: maximum normalized errors ` +
                errors.map(error => error.toExponential(3)).join(", ") + (failed ? " FAIL" : ""));
            if (failed || (index > 0 && CompareMeshDepth(samples[0], sample).failed)) {
                process.exitCode = 1;
            }
            continue;
        }
        // Stock SwiftShader picks a different texel on the aligned lower shadow boundary.
        // The hardware reference and native-to-native comparisons still check the entire frame.
        const outsideEdges = fixture === "wide-lines" ? i => OutsideWideLineEdges(i, sample.width) :
            fixture === "shadow-material" && referenceAngle === "swiftshader"
                ? i => Math.floor(i / (3 * sample.width)) !== 65 : undefined;
        const { meanError, outlierPercent, maxChannelError } = Compare(reference, sample, undefined, outsideEdges);
        console.log(
            "Three.js r" + reference.revision + " vs " + filename + ": " +
                "mean RGB error " + meanError.toFixed(4) + "/255, " +
                "pixels above 8/255 " + outlierPercent.toFixed(4) + "%",
        );
        if (fixture === "msaa") {
            const { single, resolved, pattern } = CompareMsaaRaster(sample);
            console.log(`  Native coverage: max ${single}/255 single, ${resolved}/255 resolved (${pattern})`);
            if (single > 1 || resolved > 1) {
                process.exitCode = 1;
            }
        } else if (fixture === "alpha-to-coverage") {
            const hardClip = Compare(reference, sample, [0, 0, sample.width, sample.height / 4]);
            // A changing coverage step may select one extra sample on a different driver.
            // Pixels with full or zero coverage still differ by the full foreground channel.
            if (hardClip.maxChannelError !== 0 || maxChannelError > Math.ceil(255 / 4)) {
                process.exitCode = 1;
            }
        } else if (["rect-area-light", "cube-camera"].includes(fixture) && maxChannelError > 1) {
            process.exitCode = 1;
        } else if (fixture === "cube-environment" && maxChannelError > 8) {
            console.error(`${filename}: captured environment channels differ by ${maxChannelError}/255`);
            process.exitCode = 1;
        } else if (!softwareGlitch && !stockSao &&
            (meanError > fullImageLimit[0] || outlierPercent > fullImageLimit[1])) {
            process.exitCode = 1;
        }
        if (hdrEnvironmentBenchmark) {
            if (hdrBackground) {
                // Exclude the sphere silhouettes when checking the panorama's sharp source.
                const sky = Compare(reference, sample, [0, 0, sample.width, 50]);
                console.log(`  sky: ${sky.meanError.toFixed(4)}/255, ${sky.outlierPercent.toFixed(4)}%`);
            }
            for (const [name, bounds] of hdrEnvironmentRegions) {
                const error = Compare(reference, sample, bounds);
                console.log(`  ${name}: ${error.meanError.toFixed(4)}/255, ${error.outlierPercent.toFixed(4)}%`);
            }
        }
        if (saoPixelCenter || (fixture === "gtao" && !stockGtao && referenceAngle === "metal")) {
            console.log(`  Maximum channel error: ${maxChannelError}/255`);
            if (maxChannelError > 1) {
                process.exitCode = 1;
            }
        }
        if (fixture === "shader-pass" || fixture === "shadow-material" ||
            fixture === "render-order" || fixture === "material-blending" || fixture === "custom-blending" ||
            fixture === "depth-controls" || fixture === "depth-functions" || fixture === "color-write" ||
            fixture === "polygon-offset" || fixture === "transparent-faces" || fixture === "transmission-backfaces" || fixture === "material-sides" ||
            ((matcap || toon || fixture === "wireframe" || fixture === "sprites") &&
                referenceAngle === "metal")) {
            console.log(`  Maximum channel error: ${maxChannelError}/255`);
            if (maxChannelError > (toon ? 2 : 1)) process.exitCode = 1;
        }
        if (fixture === "rough-diffuse") {
            console.log(`  Maximum channel error: ${maxChannelError}/255`);
        }
        if ((fixture === "transition" || (fixture === "glitch" && !softwareGlitch)) &&
            maxChannelError > 1) {
            process.exitCode = 1;
        }
        if (sampleAA) {
            // SwiftShader and the GPU can assign different coverage at the same subpixel edge.
            // All other pixels still have to agree to within one readback byte.
            const stable = softwareSsaa
                ? Compare(reference, sample, undefined,
                    offset => OutsideSsaaEdges(offset, fixture === "taa" ? 8 : 6)).maxChannelError
                : maxChannelError;
            console.log(`  Maximum channel error: ${maxChannelError}/255, stable pixels ${stable}/255`);
            if (stable > 1) {
                process.exitCode = 1;
            }
        }
        if (fixture === "cube-texture") {
            const stable = softwareCube
                ? Compare(reference, sample, undefined, StableCubeTexel).maxChannelError
                : maxChannelError;
            console.log(`  Maximum channel error: ${maxChannelError}/255, stable pixels ${stable}/255`);
            if (stable > (softwareCube ? 3 : 2)) {
                process.exitCode = 1;
            }
        }
        if (fixture === "render-pixelated") {
            console.log(`  Maximum channel error: ${maxChannelError}/255`);
            if (maxChannelError > 1) {
                process.exitCode = 1;
            }
        }
        if (fixture === "outline") {
            console.log(`  Maximum channel error: ${maxChannelError}/255`);
            if (maxChannelError > 1) {
                process.exitCode = 1;
            }
        }
        if (fixture === "tone-mapping") {
            // An incorrect exposure or transfer can be confined to a handful of ramp steps.
            console.log(`  Maximum channel error: ${maxChannelError}/255`);
            if (maxChannelError > 2) {
                process.exitCode = 1;
            }
        }
        if (fixture === "camera-view-offset" ||
            (fixture === "gltf-cameras" && referenceAngle === "swiftshader" &&
                index % frames.length === 2)) {
            const { stable, changed } = CompareCameraEdges(reference, sample);
            const edgeBudget = fixture === "gltf-cameras" ? 8 : referenceAngle === "swiftshader" ? 24 : 4;
            console.log(`  Camera stable pixels: max ${stable}/255, coverage differences: ${changed}`);
            if (stable > 1 || changed > edgeBudget) process.exitCode = 1;
        } else if (["gltf-triangle-modes", "gltf-punctual", "gltf-cameras", "texture-overlay"].includes(fixture)) {
            // Allow one byte of UNORM rounding while treating any shifted edge as a failure.
            console.log(`  Maximum channel error: ${maxChannelError}/255`);
            if (maxChannelError > 1) {
                process.exitCode = 1;
            }
        }
        if (fixture === "wide-lines") {
            const edgeError = CompareWideLineEdges(reference, sample);
            console.log(`  Maximum channel error: body ${maxChannelError}/255, matched DPR edges ${edgeError}/255`);
            if (maxChannelError > 1 || edgeError > 1) {
                process.exitCode = 1;
            }
        }
        if (fixture === "wide-lines-aa") {
            // Bound the worst pixel as well as the aggregate error. A visible cap defect
            // can be concentrated in a few pixels and lost in the full-image average.
            console.log(`  Maximum channel error: ${maxChannelError}/255`);
            if (maxChannelError > 8) {
                process.exitCode = 1;
            }
        }
        if (objKind === "cards" || objKind === "cloud") {
            console.log(`  Maximum channel error: ${maxChannelError}/255`);
            if (maxChannelError > 1) {
                process.exitCode = 1;
            }
        } else if (objKind === "primitives") {
            const { body, sprites, endpoints } = CompareObjPrimitives(reference, sample);
            console.log(`  Maximum channel error: body ${body}/255, sprites ${sprites}/255, endpoint colors ${endpoints}/255`);
            if (body > 1 || sprites > 2 || endpoints > 1 ||
                (referenceAngle === "metal" && maxChannelError > 1)) {
                process.exitCode = 1;
            }
        } else if (objKind === "character") {
            // Exclude the uniform clear color when testing the JPEGs on the character. The
            // software reference has a few silhouette coverage changes and different mip rounding.
            const clear = [15, 26, 36];
            const foreground = i => clear.some((channel, c) =>
                reference.pixels[i + c] !== channel || sample.pixels[i + c] !== channel);
            const regions = [
                ["foreground", [0, 0, 384, 384], 0.08, 0.15],
                ["face and hair", [0, 42, 384, 105], 0.22, 0.28],
                ["jacket and hands", [0, 105, 384, 230], 0.065, 0.15],
                ["trousers and shoes", [0, 230, 384, 355], 0.055, 0.12],
            ];
            for (const [name, bounds, maxMean, maxOutliers] of regions) {
                const error = Compare(reference, sample, bounds, foreground);
                const outlierLimit = referenceAngle === "metal" ? 0 : maxOutliers;
                console.log(`  ${name}: ${error.meanError.toFixed(4)}/255, ${error.outlierPercent.toFixed(4)}%`);
                if (error.meanError > maxMean || error.outlierPercent > outlierLimit) {
                    process.exitCode = 1;
                }
            }
        }
        if (fixture === "gltf-lines" && khronosCorrection) {
            // Native APIs choose different endpoints for aliased lines. Hold the remaining
            // pixels to one byte so a coverage shift or missing part of a line fails.
            const lowerCorner = index % frames.length === 0 ? 56 : 60;
            const endpoints = [[8, 10], [12, 23], [76, 23], [20, 33], [83, 33],
                [20, lowerCorner], [52, 61], [14, 66]];
            const excluded = new Set(endpoints.map(([x, y]) => (y * sample.width + x) * 3));
            const body = Compare(reference, sample, undefined, i => !excluded.has(i));
            const changedEndpoints = Math.round(outlierPercent * sample.width * sample.height / 100);
            console.log(`  Line bodies: max ${body.maxChannelError}/255, endpoint coverage deltas: ${changedEndpoints}`);
            if (body.maxChannelError > 1 || changedEndpoints > endpoints.length) {
                process.exitCode = 1;
            }
        }
        if (fixture === "smaa" && sharedPostInput) {
            // Measure the union of changed edges so flat pixels cannot hide a bad search
            // or an implementation that leaves all geometry jagged.
            const changed = i => [0, 1, 2].some(channel => {
                const base = sharedPostInput.pixels[i + channel];
                return Math.abs(reference.pixels[i + channel] - base) > 2 ||
                    Math.abs(sample.pixels[i + channel] - base) > 2;
            });
            const edgeError = Compare(reference, sample, undefined, changed);
            // The software reference has larger edge-local variation on identical input.
            // Keep a separate, tightly scoped edge budget for it.
            const maxEdgeMean = referenceAngle === "metal" ? 0.35 : 1.1;
            const maxEdgeOutliers = referenceAngle === "metal" ? 0.5 : 4.5;
            console.log(`  changed edges: ${edgeError.meanError.toFixed(4)}/255, ${edgeError.outlierPercent.toFixed(4)}%`);
            if (edgeError.meanError > maxEdgeMean || edgeError.outlierPercent > maxEdgeOutliers) {
                process.exitCode = 1;
            }
        }
        const poseIndex = index % frames.length;
        const pose = fixture === "model" ? model.poses[poseIndex] : null;
        if (pose?.morph && model.poses[poseIndex - 1]?.time === pose.time) {
            const difference = CompareMorph(frames[poseIndex - 1], reference, samples[index - 1], sample);
            console.log(`  ${pose.morph} change region: ${difference.meanError.toFixed(4)}/255, ${difference.outlierPercent.toFixed(4)}%`);
            if (difference.meanError > maxMeanError || difference.outlierPercent > maxOutlierPercent) {
                process.exitCode = 1;
            }
        }
        const poseErrors = [];
        const boundsToCheck = officialExampleRegions ?? regionsByFixture.get(fixture);
        if (boundsToCheck) {
            for (const [name, bounds] of boundsToCheck) {
                const result = Compare(reference, sample, bounds, outsideEdges);
                if (softwareGlitch && name !== "original" && name !== "idle") {
                    const { mismatched, constrained, bias } = CompareGlitchSnow(reference, sample, bounds);
                    console.log(`  ${name}: ${result.meanError.toFixed(4)}/255 raw, ${mismatched} chroma failures, ${constrained.toFixed(2)}% with unclipped pairs, brightness bias ${bias.toFixed(4)}/255`);
                    if (mismatched !== 0 || constrained < 50 || bias > 2) {
                        process.exitCode = 1;
                    }
                    continue;
                }
                if (fixture !== "lit") {
                    console.log(`  ${name}: ${result.meanError.toFixed(4)}/255, ${result.outlierPercent.toFixed(4)}%`);
                }
                if (stockSao && name.endsWith(" raw")) {
                    const density = CompareSaoDensity(reference, sample, bounds);
                    console.log(`    8×8 block mean error: ${density.toFixed(4)}/255`);
                    if (density > (referenceAngle === "metal" ? 0.75 : 1.75)) {
                        process.exitCode = 1;
                    }
                    continue;
                }
                // These limits cover the measured original Three.js driver-to-driver spread.
                const limits = softwareHalftone && name === "dots / linear" ? [0.6, 5] :
                    fixture === "lambert" ? [0.30, 0.45] :
                    ["classic-environment", "basic-environment"].includes(fixture) ? [0.20, 0.30] :
                    // Matched Metal rasterization isolates the Phong normal-map seams.
                    fixture === "hemisphere" ? (referenceAngle === "metal" ? [0.025, 0.33] : [0.30, 0.33]) :
                    fixture === "light-probe" ? [0.18, 0.30] :
                    fixture.startsWith("fog-") ? [0.25, 0.30] :
                    fixture === "punctual-decay" ? [0.20, 0.22] :
                    fixture === "rough-diffuse" ? [0.15, 0] :
                    softwareHalftone && name === "diamonds / darker" ? [0.35, 3.5] :
                    stockSao && name.endsWith(" composite") ?
                        (referenceAngle === "metal" ? [0.30, 0.1] : [0.75, 0.40]) :
                    stockSao && name.endsWith(" blur") ?
                        (referenceAngle === "metal" ? [0.55, 0.1] : [1.4, 0.65]) :
                    // Only the stock GTAO composite and denoise tiles use a different noise tile.
                    stockGtao && name.endsWith(" composite") ? [0.49, 1.0] :
                    stockGtao && name.endsWith(" denoise") ? [1.2, 4.0] :
                    // The low-resolution trace magnifies nearest-depth coverage differences.
                    fixture === "ssr" && name.endsWith(" half-resolution") ?
                        (softwareSsr && stockSsr ? [0.65, 2.0] : [0.37, 1.9]) :
                    softwareSsr && name.endsWith(" thick hits") ? [0.40, 1.55] :
                    softwareSsr && name.endsWith(" raw") ? [0.28, 0.8] :
                    softwareSsr && name.endsWith(" selection mask") ? [0.45, 0.22] :
                    fixture === "ssr" && referenceAngle === "metal" ? [0.035, 0.1] :
                    fixture === "planar-reflection" ? [0.18, 0.25] :
                    fixture === "shader-pass" ? [0.06, 0] :
                    fixture === "depth-mirror" ?
                        (referenceAngle === "metal" ? [0.08, 0.05] : [0.30, 0.08]) :
                    (softwareSsaa || fixture === "cube-texture") ? fullImageLimit :
                    [maxMeanError, maxOutlierPercent];
                const failed = result.meanError > limits[0] || result.outlierPercent > limits[1];
                if (officialKind) {
                    poseErrors.push({ frame: OfficialExampleFrames(officialKind)[poseErrors.length],
                        meanAbsoluteRgb: result.meanError, pixelsAbove8Percent: result.outlierPercent,
                        maxChannelError: result.maxChannelError, passed: !failed });
                }
                if (failed) {
                    console.error(`${filename}: ${name} failed (${result.meanError.toFixed(4)}/255, ${result.outlierPercent.toFixed(4)}%)`);
                    process.exitCode = 1;
                }
            }
        }
        if (officialKind) {
            console.log("Official pixel comparison " + JSON.stringify({
                backend: basename(filename, ".ppm"), frames: poseErrors,
                passed: poseErrors.length === OfficialExampleFrames(officialKind).length &&
                    poseErrors.every(pose => pose.passed) && meanError <= fullImageLimit[0] &&
                    outlierPercent <= fullImageLimit[1],
            }));
        }
        if (regions) {
            for (const [name, [r, g, b]] of dragonRegions) {
                const inRegion = (i) => regions.pixels[i] === r && regions.pixels[i + 1] === g &&
                    regions.pixels[i + 2] === b;
                const error = Compare(reference, sample, undefined, inRegion);
                const failed = error.meanError > maxMeanError || error.outlierPercent > maxOutlierPercent;
                console.log(`  ${name}: ${error.meanError.toFixed(4)}/255, ${error.outlierPercent.toFixed(4)}%${failed ? " FAIL" : ""}`);
                if (failed) {
                    process.exitCode = 1;
                }
            }
            if (index > 0 && index % frames.length === 1) {
                const inDragon = (i) => regions.pixels[i] === 255 && regions.pixels[i + 1] === 0 &&
                    regions.pixels[i + 2] === 0;
                const opticalDifference = Compare(samples[index - 1], sample, undefined, inDragon);
                console.log(`  Transmission on/off mean RGB delta: ${opticalDifference.meanError.toFixed(4)}/255`);
                if (opticalDifference.meanError < 10) {
                    console.error("Transmission did not substantially change the dragon pixels");
                    process.exitCode = 1;
                }
            }
        }
        if (index >= frames.length) {
            const nativeBase = samples[index % frames.length];
            const parity = Compare(nativeBase, sample, undefined, outsideEdges);
            console.log(`  Native backend delta: ${parity.meanError.toFixed(4)}/255, ${parity.outlierPercent.toFixed(4)}%`);
            if (fixture === "alpha-to-coverage" && parity.maxChannelError > Math.ceil(255 / 4)) {
                process.exitCode = 1;
            }
            if (fixture !== "msaa" && fixture !== "alpha-to-coverage" &&
                (parity.meanError > maxMeanError || parity.outlierPercent > maxOutlierPercent)) {
                process.exitCode = 1;
            }
            if (["gltf-cameras", "camera-view-offset", "wireframe", "rect-area-light"].includes(fixture) &&
                parity.maxChannelError !== 0) {
                process.exitCode = 1;
            }
            if ((fixture === "rough-diffuse" || fixture === "shadow-material" ||
                    fixture === "render-order" || fixture === "material-blending" || fixture === "custom-blending" ||
                    fixture === "depth-controls" || fixture === "depth-functions" || fixture === "color-write" ||
                    fixture === "polygon-offset" || fixture === "transparent-faces" || fixture === "transmission-backfaces" || fixture === "material-sides" ||
                    fixture === "sprites" || matcap) &&
                parity.maxChannelError > 1) {
                process.exitCode = 1;
            }
            if (toon && parity.maxChannelError > 2) {
                process.exitCode = 1;
            }
            if (fixture === "wide-lines" &&
                (parity.maxChannelError > 1 || CompareWideLineEdges(nativeBase, sample) > 1)) {
                process.exitCode = 1;
            }
            if (fixture === "planar-reflection" &&
                (parity.meanError > 0.04 || parity.outlierPercent > 0.05)) {
                process.exitCode = 1;
            }
            if (fixture === "depth-mirror" && parity.maxChannelError > 1) {
                process.exitCode = 1;
            }
            if (fixture === "shader-pass" && parity.maxChannelError !== 0) {
                process.exitCode = 1;
            }
            const strictParity = ["wide-lines-aa", "texture-overlay", "glitch", "transition", "ssaa", "ssao", "sao",
                "gtao", "ssr", "taa", "cube-texture", "render-pixelated", "outline"]
                .includes(fixture);
            const exactParity = fixture === "transition" || fixture === "render-pixelated" ||
                fixture === "outline" || fixture === "clipping-planes" || fixture === "material-clipping";
            if ((strictParity || exactParity) && parity.maxChannelError > (exactParity ? 0 : 1)) {
                process.exitCode = 1;
            }
            if ((["cards", "cloud", "primitives"].includes(objKind) && parity.maxChannelError > 1) ||
                (objKind === "character" && parity.maxChannelError > 8)) {
                process.exitCode = 1;
            }
        }
    }
} finally {
    await browser?.close();
    server.close();
}
