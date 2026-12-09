/**
 * @file three-scene.mjs
 * @brief Captures the pinned Three.js WebGL reference scene into top-down RGB pixels.
 */

import * as THREE from "/three/three.module.js";
import { FXAAShader } from "three/addons/shaders/FXAAShader.js";
import { OutputPass } from "three/addons/postprocessing/OutputPass.js";
import { AfterimagePass } from "three/addons/postprocessing/AfterimagePass.js";
import { GlitchPass } from "three/addons/postprocessing/GlitchPass.js";
import { RenderTransitionPass } from "three/addons/postprocessing/RenderTransitionPass.js";
import { EffectComposer } from "three/addons/postprocessing/EffectComposer.js";
import { RenderPass } from "three/addons/postprocessing/RenderPass.js";
import { SavePass } from "three/addons/postprocessing/SavePass.js";
import { MaskPass, ClearMaskPass } from "three/addons/postprocessing/MaskPass.js";
import { ShaderPass } from "three/addons/postprocessing/ShaderPass.js";
import { ColorifyShader } from "three/addons/shaders/ColorifyShader.js";
import { BrightnessContrastShader } from "three/addons/shaders/BrightnessContrastShader.js";
import { SSAARenderPass } from "three/addons/postprocessing/SSAARenderPass.js";
import { SSAOPass } from "three/addons/postprocessing/SSAOPass.js";
import { SAOPass } from "three/addons/postprocessing/SAOPass.js";
import { GTAOPass } from "three/addons/postprocessing/GTAOPass.js";
import { SSRPass } from "three/addons/postprocessing/SSRPass.js";
import { Reflector } from "three/addons/objects/Reflector.js";
import { ReflectorForSSRPass } from "three/addons/objects/ReflectorForSSRPass.js";
import { TAARenderPass } from "three/addons/postprocessing/TAARenderPass.js";
import { BokehPass } from "three/addons/postprocessing/BokehPass.js";
import { SMAAPass } from "three/addons/postprocessing/SMAAPass.js";
import { LUTPass } from "three/addons/postprocessing/LUTPass.js";
import { TexturePass } from "three/addons/postprocessing/TexturePass.js";
import { CubeTexturePass } from "three/addons/postprocessing/CubeTexturePass.js";
import { LightProbeGenerator } from "three/addons/lights/LightProbeGenerator.js";
import { RenderPixelatedPass } from "three/addons/postprocessing/RenderPixelatedPass.js";
import { OutlinePass } from "three/addons/postprocessing/OutlinePass.js";
import { HalftonePass } from "three/addons/postprocessing/HalftonePass.js";
import { LUTCubeLoader } from "three/addons/loaders/LUTCubeLoader.js";
import { LUT3dlLoader } from "three/addons/loaders/LUT3dlLoader.js";
import { LUTImageLoader } from "three/addons/loaders/LUTImageLoader.js";
import { UnrealBloomPass } from "three/addons/postprocessing/UnrealBloomPass.js";
import { FullScreenQuad } from "three/addons/postprocessing/Pass.js";
import { CopyShader } from "three/addons/shaders/CopyShader.js";
import { msaaHeight, msaaTriangles, msaaWidth } from "./msaa-fixture.mjs";

/**
 * @brief Generate the same symmetric checker as the native comparison scene.
 * @param {boolean} srgb Treat source RGB bytes as sRGB when enabled.
 * @return {THREE.DataTexture} Base-color texture with linear resampling and a single mip level.
 */
function Checkerboard(srgb) {
    const size = 15;
    const bytes = new Uint8Array(size * size * 4);
    for (let y = 0; y < size; ++y) {
        for (let x = 0; x < size; ++x) {
            const intensity = (Math.floor(x / 3) + Math.floor(y / 3)) % 2 === 0 ? 255 : 70;
            bytes.set([intensity, intensity, intensity, 255], (y * size + x) * 4);
        }
    }

    const texture = new THREE.DataTexture(bytes, size, size);
    texture.colorSpace = srgb ? THREE.SRGBColorSpace : THREE.NoColorSpace;
    texture.minFilter = THREE.LinearFilter;
    texture.magFilter = THREE.LinearFilter;
    texture.needsUpdate = true;
    return texture;
}

/**
 * @brief Construct a box matched to the NXR fixture with linear colors and two-sided rasterization.
 * @param {number[]} size Box dimensions.
 * @param {number[]} color Linear RGB tint.
 * @param {THREE.Texture|null} map Optional base-color texture.
 * @return {THREE.Mesh} Unlit reference object.
 */
function Box(size, color, map = null) {
    const geometry = new THREE.BoxGeometry(...size);
    const tint = new THREE.Color().setRGB(...color, THREE.LinearSRGBColorSpace);
    return new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ color: tint, map, side: THREE.DoubleSide }));
}

/**
 * @brief Create a uniform color or data texture matching one NXR material texel.
 */
function Texel(rgba, srgb = false, width = 1, height = 1) {
    const texture = new THREE.DataTexture(new Uint8Array(rgba), width, height);
    texture.colorSpace = srgb ? THREE.SRGBColorSpace : THREE.NoColorSpace;
    texture.minFilter = THREE.LinearFilter;
    texture.magFilter = THREE.LinearFilter;
    texture.needsUpdate = true;
    return texture;
}

/**
 * @brief Build the exact indexed normal-map panel used by the native fixture.
 */
function Panel(tangents) {
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute("position", new THREE.Float32BufferAttribute([
        -0.63, -0.25, 0, 0.63, -0.25, 0, 0.63, 0.25, 0, -0.63, 0.25, 0,
    ], 3));
    geometry.setAttribute("uv", new THREE.Float32BufferAttribute([0, 1, 1, 1, 1, 0, 0, 0], 2));
    geometry.setAttribute("normal", new THREE.Float32BufferAttribute([0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1], 3));
    if (tangents) {
        geometry.setAttribute("tangent", new THREE.Float32BufferAttribute([
            1, 0, 0, -1, 1, 0, 0, -1, 1, 0, 0, -1, 1, 0, 0, -1,
        ], 4));
    }
    geometry.setIndex([0, 1, 2, 0, 2, 3]);
    return geometry;
}

/**
 * @brief Populate the camera and materials paired with renderThreeLitScene() in lit-scenes.cc.
 */
function PopulateLitScene(scene, camera) {
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    camera.position.set(0.45, 0.30, 5.2);
    camera.lookAt(0, 0, 0);
    const sun = new THREE.DirectionalLight(rgb(1, 0.86, 0.68), 2.2);
    sun.position.set(2.6, 3.1, 4.1);
    scene.add(sun);
    const point = new THREE.PointLight(rgb(0.52, 0.68, 1), 6, 6.8, 2);
    point.position.set(-1.7, 0.7, 2.4);
    scene.add(point, new THREE.AmbientLight(rgb(0.62, 0.75, 1), 0.44));

    const geometry = new THREE.SphereGeometry(0.65, 32, 20);
    const packed = Texel([182, 182, 208, 255]);
    const pbr = new THREE.MeshPhysicalMaterial({
        color: rgb(0.38, 0.18, 0.08), roughness: 0.76, metalness: 0.72, ior: 1.68,
        map: Checkerboard(true), roughnessMap: packed, metalnessMap: packed,
        aoMap: Texel([127, 255, 255, 255]), aoMapIntensity: 0.7,
        emissive: rgb(0.07, 0.04, 0.02), emissiveMap: Texel([95, 190, 246, 255], true),
    });
    const left = new THREE.Mesh(geometry, pbr);
    left.position.set(-0.94, 0.34, 0);
    left.scale.set(-1.15, 0.95, 1);
    scene.add(left);

    const phong = new THREE.MeshPhongMaterial({
        color: rgb(0.10, 0.31, 0.65), specular: rgb(0.30, 0.25, 0.20), shininess: 21,
        specularMap: Texel([168, 255, 255, 255]),
    });
    const right = new THREE.Mesh(geometry, phong);
    right.position.set(0.89, 0.33, 0.04);
    scene.add(right);

    // Separate supplied and UV-derived tangents while keeping identical normal-map inputs.
    const mapped = new THREE.MeshStandardMaterial({
        color: rgb(0.22, 0.50, 0.24), roughness: 0.42,
        normalMap: Texel([162, 92, 236, 255]), normalScale: new THREE.Vector2(0.65, 0.78),
    });
    for (const side of [-1, 1]) {
        const surface = new THREE.Mesh(Panel(side > 0), mapped);
        surface.position.set(side * 0.93, -0.83, 0.1);
        surface.rotation.y = side * 0.23;
        scene.add(surface);
    }

    const objectNormals = new THREE.Mesh(Panel(false), new THREE.MeshStandardMaterial({
        color: rgb(0.22, 0.50, 0.24), roughness: 0.42,
        normalMap: Texel([104, 177, 241, 255]), normalMapType: THREE.ObjectSpaceNormalMap,
    }));
    objectNormals.position.set(-0.93, -1.48, 0);
    objectNormals.rotation.set(0.20, -0.32, 0.06);
    objectNormals.scale.set(1, 0.85, 1.3);
    scene.add(objectNormals);

    const height = Texel([0, 255, 255, 255, 128, 255, 255, 255, 60, 255, 255, 255, 255, 255, 255, 255], false, 2, 2);
    const bumped = new THREE.Mesh(Panel(false), new THREE.MeshStandardMaterial({
        color: rgb(0.22, 0.50, 0.24), roughness: 0.42,
        bumpMap: height, bumpScale: 2.5, displacementMap: height, displacementScale: 0.52, displacementBias: -0.12,
    }));
    bumped.position.set(0.93, -1.48, 0);
    bumped.rotation.set(0.26, 0.38, 0.12);
    scene.add(bumped);

    const translucent = (rgbEmission, opacity) => new THREE.MeshPhysicalMaterial({
        color: rgb(0, 0, 0), ior: 1, emissive: rgb(...rgbEmission), opacity, transparent: true, depthWrite: false,
    });
    const near = new THREE.Mesh(Panel(false), translucent([0.68, 0.04, 0.03], 0.5));
    near.position.set(-0.28, 1.45, 0.36);
    near.scale.set(0.76, 0.56, 1);
    scene.add(near);
    const far = new THREE.Mesh(near.geometry, translucent([0.03, 0.15, 0.8], 0.38));
    far.position.set(0.23, 1.45, -0.20);
    far.scale.copy(near.scale);
    scene.add(far);
}

/**
 * @brief Populate the stock Lambert scene paired with RenderThreeLambertScene().
 * @param {THREE.Scene} scene Unlit background and the fixture's native lights and meshes.
 * @param {THREE.PerspectiveCamera} camera Camera with a 43 degree vertical field of view.
 */
function PopulateLambertScene(scene, camera) {
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    camera.position.set(0.1, 0.15, 4.6);
    camera.lookAt(0, 0, 0);
    const sun = new THREE.DirectionalLight(rgb(1, 0.78, 0.52), 1.8);
    sun.position.set(2, 3, 4);
    const point = new THREE.PointLight(rgb(0.45, 0.67, 1), 3.5, 6, 2);
    point.position.set(-1.5, 0.65, 1.8);
    scene.add(sun, point, new THREE.AmbientLight(rgb(0.58, 0.71, 1), 0.33));

    const smooth = new THREE.MeshLambertMaterial({
        color: rgb(0.65, 0.37, 0.16), map: Checkerboard(true),
        lightMap: Texel([44, 72, 115, 255]), lightMapIntensity: 1.6,
        aoMap: Texel([99, 0, 255, 255]), aoMapIntensity: 0.72,
        emissive: rgb(0.08, 0.05, 0.03), emissiveMap: Texel([95, 190, 246, 255], true),
    });
    const left = new THREE.Mesh(new THREE.SphereGeometry(0.62, 32, 20), smooth);
    left.position.set(-0.83, 0.4, 0);
    const flat = new THREE.MeshLambertMaterial({ color: rgb(0.16, 0.55, 0.32), flatShading: true });
    const right = new THREE.Mesh(new THREE.SphereGeometry(0.62, 12, 8), flat);
    right.position.set(0.83, 0.4, 0);
    scene.add(left, right);

    const cutout = new THREE.MeshLambertMaterial({
        color: rgb(0.22, 0.36, 0.62), normalMap: Texel([162, 92, 236, 255]),
        alphaMap: Texel([255, 255, 255, 255, 255, 30, 255, 255], false, 2, 1), alphaTest: 0.56,
    });
    const panel = Panel(false);
    const masked = new THREE.Mesh(panel, cutout);
    masked.position.set(-0.83, -0.77, 0);
    const blended = new THREE.Mesh(panel, cutout.clone());
    blended.material.alphaTest = 0;
    blended.material.transparent = true;
    blended.material.opacity = 0.64;
    blended.material.depthWrite = false;
    blended.position.set(0.83, -0.77, 0);
    scene.add(masked, blended);
}

/**
 * @brief Render native Three.js cube blends and diffuse scene IBL in the same six-sphere layout.
 * @param {THREE.Scene} scene Reference scene using unmodified Three.js materials.
 * @param {THREE.PerspectiveCamera} camera Camera with a 43 degree vertical field of view.
 * @param {boolean} basic Whether to use the Basic reflection and refraction cases.
 */
function PopulateClassicEnvironment(scene, camera, basic) {
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    camera.position.set(0, 0, 4.2);
    camera.lookAt(0, 0, 0);
    const sun = new THREE.DirectionalLight(rgb(1, 0.80, 0.59), 1.25);
    sun.position.set(2, 3, 4);
    scene.add(sun, new THREE.AmbientLight(rgb(0.64, 0.80, 1), 0.24));

    // Use a panorama large enough for Three.js's minimum PMREM cube-face size.
    const skyData = new Float32Array(64 * 32 * 4);
    for (let i = 0; i < skyData.length; i += 4) {
        skyData.set([0.125, 0.25, 0.375, 1], i);
    }
    const sky = new THREE.DataTexture(skyData, 64, 32, THREE.RGBAFormat, THREE.FloatType);
    sky.mapping = THREE.EquirectangularReflectionMapping;
    sky.colorSpace = THREE.LinearSRGBColorSpace;
    sky.needsUpdate = true;
    scene.environment = sky;
    scene.environmentIntensity = 0.78;

    const edge = 16;
    const faces = Array.from({ length: 6 }, (_, face) => {
        const data = new Uint8Array(edge * edge * 4);
        for (let y = 0; y < edge; ++y) {
            for (let x = 0; x < edge; ++x) {
                data.set([24 + face * 31 + x * 2, 32 + face * 7 + y * 11,
                    20 + face * 29 + (x + y) * 2, 255], (y * edge + x) * 4);
            }
        }
        return new THREE.DataTexture(data, edge, edge);
    });
    const cube = (filter, space, mapping = THREE.CubeReflectionMapping) => {
        const texture = new THREE.CubeTexture(faces, mapping);
        texture.generateMipmaps = false;
        texture.minFilter = texture.magFilter = filter;
        texture.colorSpace = space;
        texture.needsUpdate = true;
        return texture;
    };
    const linear = cube(THREE.LinearFilter, THREE.LinearSRGBColorSpace);
    const srgb = cube(THREE.NearestFilter, THREE.SRGBColorSpace);
    const refracted = cube(
        THREE.LinearFilter, THREE.LinearSRGBColorSpace, THREE.CubeRefractionMapping);
    const red = Texel([38, 255, 185, 255, 207, 20, 45, 255], false, 2, 1);
    const sphere = new THREE.SphereGeometry(0.46, basic ? 12 : 44, basic ? 8 : 28);
    const add = (material, x, y) => {
        const mesh = new THREE.Mesh(sphere, material);
        mesh.position.set(x, y, 0);
        scene.add(mesh);
    };
    if (basic) {
        add(new THREE.MeshBasicMaterial({
            color: rgb(0.68, 0.46, 0.28), envMap: linear, reflectivity: 0.84, specularMap: red,
        }), -1.23, 0.64);
        const mix = new THREE.MeshBasicMaterial({
            color: rgb(0.27, 0.44, 0.36), envMap: srgb, reflectivity: 0.72,
            combine: THREE.MixOperation, specularMap: red,
        });
        mix.envMapRotation.set(0.30, 1.15, -0.47);
        add(mix, 0, 0.64);
        const refract = new THREE.MeshBasicMaterial({
            color: rgb(0.27, 0.18, 0.31), envMap: refracted, refractionRatio: 0.64,
            reflectivity: 0.62, combine: THREE.AddOperation,
        });
        refract.envMapRotation.set(-0.18, -0.54, 0.39);
        add(refract, 1.23, 0.64);
        const back = refract.clone();
        back.side = THREE.BackSide;
        add(back, -1.23, -0.64);
        const transparent = refract.clone();
        transparent.side = THREE.DoubleSide;
        transparent.transparent = true;
        transparent.opacity = 0.58;
        add(transparent, 0, -0.64);
        const zero = mix.clone();
        zero.reflectivity = 0;
        add(zero, 1.23, -0.64);
        return;
    }
    add(new THREE.MeshLambertMaterial({
        color: rgb(0.68, 0.46, 0.28), emissive: rgb(0.07, 0.02, 0.04),
        envMap: linear, reflectivity: 0.84, specularMap: red,
    }), -1.23, 0.64);
    const mixMaterial = new THREE.MeshPhongMaterial({
        color: rgb(0.27, 0.44, 0.36), specular: rgb(0.19, 0.23, 0.27), shininess: 16,
        envMap: srgb, reflectivity: 0.72, combine: THREE.MixOperation, specularMap: red,
    });
    mixMaterial.envMapRotation.set(0.30, 1.15, -0.47);
    add(mixMaterial, 0, 0.64);
    const refraction = new THREE.MeshLambertMaterial({
        color: rgb(0.27, 0.18, 0.31), envMap: refracted, reflectivity: 0.62,
        refractionRatio: 0.64, combine: THREE.AddOperation,
    });
    refraction.envMapRotation.set(-0.18, -0.54, 0.39);
    add(refraction, 1.23, 0.64);
    const diffuse = new THREE.MeshLambertMaterial({
        color: rgb(0.49, 0.58, 0.68), aoMap: Texel([140, 8, 30, 255]), aoMapIntensity: 0.75,
    });
    add(diffuse, -1.23, -0.64);
    const phongIbl = mixMaterial.clone();
    phongIbl.envMap = null;
    add(phongIbl, 0, -0.64);
    const override = diffuse.clone();
    override.envMap = srgb;
    override.reflectivity = 0;
    add(override, 1.23, -0.64);
}

/**
 * @brief Match the four material captures rendered by the native Matcap fixture.
 * @param {THREE.Scene} scene Scene that owns the comparison objects and fog.
 * @param {THREE.Camera} camera Perspective or orthographic reference camera.
 */
function PopulateMatcap(scene, camera) {
    camera.position.set(0.28, 0.12, 4.2);
    camera.lookAt(0, 0, 0);
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    scene.fog = new THREE.Fog(rgb(0.09, 0.15, 0.21), 3.1, 6);
    scene.add(new THREE.AmbientLight(rgb(4, 1, 2), 8));

    const disk = [];
    for (let y = 0; y < 8; ++y) {
        for (let x = 0; x < 8; ++x) {
            disk.push(50 + 21 * x, 47 + 22 * y, 157 - 9 * x + 8 * y, 0);
        }
    }
    const matcap = Texel(disk, true, 8, 8);
    matcap.flipY = true;
    const sphere = new THREE.SphereGeometry(0.44, 32, 20);
    const uv = sphere.getAttribute("uv");
    for (let i = 0; i < uv.count; ++i) {
        // Geometry maps use the same top-down V convention as the native geometry.
        uv.setY(i, 1 - uv.getY(i));
    }
    const add = (geometry, material, x, y) => {
        const mesh = new THREE.Mesh(geometry, material);
        mesh.position.set(x, y, 0);
        scene.add(mesh);
    };
    const baked = new THREE.MeshMatcapMaterial({ matcap, color: rgb(0.85, 0.79, 0.98) });
    add(sphere, baked, -0.78, 0.58);
    const mapped = baked.clone();
    mapped.normalMap = Texel([162, 85, 238, 255]);
    mapped.normalScale.set(0.8, 0.65);
    mapped.displacementMap = Texel([132, 0, 0, 255]);
    mapped.displacementScale = 0.21;
    mapped.displacementBias = -0.03;
    add(sphere, mapped, 0.78, 0.58);

    add(new THREE.SphereGeometry(0.44, 16, 10),
        new THREE.MeshMatcapMaterial({ color: rgb(0.76, 0.57, 0.42), flatShading: true, fog: false }),
        -0.78, -0.58);
    const masked = baked.clone();
    masked.map = Texel([215, 174, 135, 228]);
    masked.alphaMap = Texel([255, 0, 255, 0, 255, 245, 255, 0, 255, 180, 255, 0, 255, 230, 255, 0],
        false, 2, 2);
    masked.opacity = 0.72;
    masked.alphaTest = 0.31;
    masked.transparent = true;
    add(sphere, masked, 0.78, -0.58);
}

/**
 * @brief Place the stock WebGL Toon material under the matched punctual and hemisphere lights.
 * @param {THREE.Scene} scene Scene populated with four independent Toon surface configurations.
 * @param {THREE.PerspectiveCamera} camera Camera shared with the native fixture.
 */
function PopulateToon(scene, camera) {
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    camera.position.set(0.31, 0.15, 4.2);
    camera.lookAt(0, 0, 0);
    const sun = new THREE.DirectionalLight(rgb(1, 0.83, 0.61), 1.8);
    sun.position.set(-0.9, 1.25, 1.7);
    const fill = new THREE.PointLight(rgb(0.26, 0.57, 1), 1.85, 5.5, 1.4);
    fill.position.set(-1.65, 0.15, 0);
    const spot = new THREE.SpotLight(rgb(0.86, 0.32, 0.52), 2.6, 6, 0.62, 0.7, 1.1);
    spot.position.set(1.3, -0.4, 2.25);
    scene.add(sun, fill, spot,
        new THREE.HemisphereLight(rgb(0.26, 0.42, 0.57), rgb(0.21, 0.087, 0.13), 0.68));

    const sphere = new THREE.SphereGeometry(0.46, 32, 20);
    const uv = sphere.getAttribute("uv");
    for (let i = 0; i < uv.count; ++i) {
        uv.setY(i, 1 - uv.getY(i));
    }
    const add = (geometry, material, x, y) => {
        const mesh = new THREE.Mesh(geometry, material);
        mesh.position.set(x, y, 0);
        scene.add(mesh);
    };
    const bands = new THREE.MeshToonMaterial({ color: rgb(0.68, 0.39, 0.21) });
    add(sphere, bands, -0.78, 0.58);

    const ramp = Texel([21, 255, 215, 0, 79, 12, 255, 0, 165, 140, 83, 0, 246, 30, 7, 0], false, 4, 1);
    ramp.minFilter = ramp.magFilter = THREE.NearestFilter;
    const mapped = new THREE.MeshToonMaterial({
        color: rgb(0.28, 0.63, 0.67), gradientMap: ramp,
        normalMap: Texel([154, 107, 239, 255]), normalScale: new THREE.Vector2(0.67, 0.82),
        displacementMap: Texel([132, 0, 0, 255]), displacementScale: 0.12, displacementBias: -0.025
    });
    add(sphere, mapped, 0.78, 0.58);

    const baked = new THREE.MeshToonMaterial({
        color: rgb(0.53, 0.67, 0.29), gradientMap: ramp,
        aoMap: Texel([112, 255, 3, 255]), aoMapIntensity: 0.65,
        lightMap: Texel([43, 30, 75, 255]), lightMapIntensity: 1.4,
        emissive: rgb(0.08, 0.01, 0.13), emissiveMap: Texel([174, 250, 205, 255])
    });
    // r187's WebGL program reads flatShading, but the Toon constructor leaves it undeclared.
    baked.flatShading = true;
    add(new THREE.SphereGeometry(0.46, 14, 10), baked, -0.78, -0.58);
    add(sphere, new THREE.MeshToonMaterial({
        color: rgb(0.6, 0.32, 0.73), map: Texel([218, 174, 198, 235]),
        alphaMap: Texel([255, 0, 255, 0, 255, 245, 255, 0, 255, 180, 255, 0, 255, 233, 255, 0],
            false, 2, 2),
        opacity: 0.67, alphaTest: 0.3, transparent: true
    }), 0.78, -0.58);
}

/**
 * @brief Pair Three.js hemisphere lights and Phong texture channels with the native scene.
 * @param {THREE.Scene} scene Scene filled with stock Three.js lights and materials.
 * @param {THREE.PerspectiveCamera} camera Camera with a 43 degree vertical field of view.
 */
function PopulateHemisphereLighting(scene, camera) {
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    camera.position.set(0.10, 0.17, 4.2);
    camera.lookAt(0, 0, 0);
    const sky = new THREE.HemisphereLight(rgb(0.26, 0.58, 0.98), rgb(0.82, 0.20, 0.09), 1.8);
    const rig = new THREE.Group();
    rig.position.set(-0.75, 0.40, 0.20);
    rig.scale.set(2, 0.65, 1.3);
    const fill = new THREE.HemisphereLight(rgb(0.59, 0.63, 0.14), rgb(0.03, 0.29, 0.58), 0.86);
    fill.position.set(-0.48, 0.12, 0.8);
    rig.add(fill);
    const balanced = new THREE.HemisphereLight(
        rgb(0.25, 0.70, 0.53), rgb(0.51, 0.23, 0.41), 0.27);
    balanced.position.set(0, 0, 0);
    const excluded = new THREE.HemisphereLight(rgb(1, 0, 0), rgb(0, 1, 0), 6);
    excluded.layers.set(1);
    const sun = new THREE.DirectionalLight(rgb(1, 0.76, 0.50), 1.35);
    sun.position.set(2, 3, 4);
    scene.add(sky, rig, balanced, excluded, sun, new THREE.AmbientLight(rgb(0.12, 0.19, 0.41), 0.27));

    const sphere = new THREE.SphereGeometry(0.46, 32, 20);
    const original = sphere.getAttribute("uv");
    const bakedUv = [], aoUv = [];
    for (let i = 0; i < original.count; ++i) {
        const u = original.getX(i), v = original.getY(i);
        // Match the native top-down UVs before the normal shader derives its tangent frame.
        original.setY(i, 1 - v);
        bakedUv.push(1 - u, v);
        aoUv.push(1 - v, u);
    }
    sphere.setAttribute("uv1", new THREE.Float32BufferAttribute(bakedUv, 2));
    sphere.setAttribute("uv2", new THREE.Float32BufferAttribute(aoUv, 2));
    const add = (material, x, y) => {
        const mesh = new THREE.Mesh(sphere, material);
        mesh.position.set(x, y, 0);
        scene.add(mesh);
    };
    const baked = Texel([82, 24, 120, 255, 34, 144, 62, 255], true, 2, 1);
    baked.channel = 1;
    baked.offset.x = 0.10;
    baked.repeat.x = 0.76;
    const ao = Texel([38, 229, 79, 255, 216, 17, 26, 255], false, 2, 1);
    ao.channel = 2;
    ao.offset.x = 0.14;
    ao.repeat.x = 0.72;
    const phong = new THREE.MeshPhongMaterial({
        color: rgb(0.36, 0.52, 0.69), specular: rgb(0.26, 0.31, 0.38), shininess: 20,
        specularMap: Texel([166, 27, 242, 255]),
        normalMap: Texel([150, 80, 240, 255]),
        emissive: rgb(0.028, 0.04, 0.02),
        lightMap: baked, lightMapIntensity: 1.65, aoMap: ao, aoMapIntensity: 0.8,
    });
    add(phong, -1.23, 0.64);
    const unoccluded = phong.clone();
    unoccluded.aoMapIntensity = 0;
    add(unoccluded, 0, 0.64);
    const flat = phong.clone();
    flat.lightMapIntensity = 0;
    flat.flatShading = true;
    flat.normalMap = null;
    add(flat, 1.23, 0.64);
    add(new THREE.MeshLambertMaterial({ color: rgb(0.70, 0.62, 0.40) }), -1.23, -0.64);
    add(new THREE.MeshStandardMaterial({ color: rgb(0.30, 0.59, 0.44), roughness: 0.42 }),
        0, -0.64);
    add(new THREE.MeshStandardMaterial({
        color: rgb(0.69, 0.50, 0.29), roughness: 0.42, metalness: 1,
    }), 1.23, -0.64);
}

/**
 * @brief Illuminate a fixed scene with the stock Three.js probe generator and authored SH.
 * @param {THREE.Scene} scene Reference scene with generated probe, authored probe and controls.
 * @param {THREE.PerspectiveCamera} camera Off-axis camera checks world-space probe orientation.
 */
function PopulateLightProbe(scene, camera) {
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    camera.position.set(0.38, -0.22, 4.2);
    camera.lookAt(0, 0, 0);

    // The stock addon reads source images through Canvas2D. Opaque byte faces round-trip exactly.
    const size = 96;
    const faces = Array.from({ length: 6 }, (_, face) => {
        const image = document.createElement("canvas");
        image.width = image.height = size;
        const context = image.getContext("2d");
        const pixels = context.createImageData(size, size);
        for (let y = 0; y < size; ++y) {
            for (let x = 0; x < size; ++x) {
                pixels.data.set([
                    20 + face * 30 + Math.floor(x * 54 / (size - 1)),
                    28 + (5 - face) * 23 + Math.floor(y * 88 / (size - 1)),
                    35 + (face % 3) * 63 + Math.floor((x + y) * 34 / (size - 1)),
                    255,
                ], (y * size + x) * 4);
            }
        }
        context.putImageData(pixels, 0, 0);
        return image;
    });
    const cube = new THREE.CubeTexture(faces);
    cube.colorSpace = THREE.SRGBColorSpace;
    const generated = LightProbeGenerator.fromCubeTexture(cube);
    generated.intensity = 0.77;
    const rig = new THREE.Group();
    rig.rotation.set(0.9, -0.46, 0.27);
    rig.position.set(3, -1, 2);
    rig.add(generated);
    const authored = new THREE.SphericalHarmonics3().fromArray([
        0.33, 0.40, 0.25, -0.12, 0.17, 0.04, 0.08, -0.06, 0.15,
        0.14, -0.09, 0.07, 0.11, 0.09, -0.05, -0.08, 0.06, 0.09,
        0.09, -0.03, 0.16, 0.07, -0.10, 0.06, -0.09, 0.07, 0.08,
    ]);
    const probe = new THREE.LightProbe(authored, 0.63);
    const ignored = new THREE.LightProbe(authored, 20);
    ignored.layers.set(1);
    const disabled = new THREE.LightProbe(authored, 0);
    const sky = new THREE.HemisphereLight(rgb(0.21, 0.25, 0.40), rgb(0.54, 0.12, 0.08), 0.45);
    const sun = new THREE.DirectionalLight(rgb(1, 0.74, 0.60), 0.58);
    sun.position.set(-2, 4, 3);
    scene.add(rig, probe, ignored, disabled, sky, sun);

    const geometry = new THREE.SphereGeometry(0.46, 32, 20);
    const add = (material, x, y) => {
        const mesh = new THREE.Mesh(geometry, material);
        mesh.position.set(x, y, 0);
        scene.add(mesh);
    };
    add(new THREE.MeshLambertMaterial({ color: rgb(0.66, 0.49, 0.30) }), -1.23, 0.64);
    add(new THREE.MeshLambertMaterial({
        color: rgb(0.66, 0.49, 0.30), aoMap: Texel([116, 241, 16, 255]), aoMapIntensity: 0.75,
        lightMap: Texel([54, 49, 124, 255], true),
    }), 0, 0.64);
    add(new THREE.MeshPhongMaterial({
        color: rgb(0.38, 0.58, 0.71), specular: rgb(0.22, 0.16, 0.17), shininess: 19,
        emissive: rgb(0.028, 0.015, 0.04),
    }), 1.23, 0.64);
    add(new THREE.MeshStandardMaterial({ color: rgb(0.37, 0.55, 0.44), roughness: 0.48 }),
        -1.23, -0.64);
    add(new THREE.MeshStandardMaterial({
        color: rgb(0.72, 0.53, 0.29), roughness: 0.48, metalness: 1,
    }), 0, -0.64);
    add(new THREE.MeshBasicMaterial({ color: rgb(0.16, 0.22, 0.31) }), 1.23, -0.64);
}

/**
 * @brief Pair the native fog fixture with stock Three.js materials and depth fog.
 */
function PopulateFog(scene, camera, exponential) {
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    camera.position.set(0, 0, 6);
    camera.lookAt(0, 0, 0);
    const haze = rgb(0.21, 0.37, 0.58);
    scene.fog = exponential ? new THREE.FogExp2(haze, 0.225) : new THREE.Fog(haze, 1.4, 7.4);

    const place = (object, x, y, depth) => {
        const scale = exponential ? 1 : depth / 6;
        object.position.set(x * scale, y * scale, 6 - depth);
        object.scale.set(scale, 2 * scale, scale);
    };
    const geometry = Panel(false);
    const add = (material, x, y, depth) => {
        const mesh = new THREE.Mesh(geometry, material);
        place(mesh, x, y, depth);
        scene.add(mesh);
        return mesh;
    };
    add(new THREE.MeshBasicMaterial({ color: rgb(0.82, 0.19, 0.08) }), -1.88, 0.91, 3).rotation.y = 0.54;
    add(new THREE.MeshLambertMaterial({
        color: rgb(0.52, 0.67, 0.19), lightMap: Texel([31, 53, 84, 255]),
    }), 0, 0.91, 5.3);
    add(new THREE.MeshBasicMaterial({ color: rgb(0.72, 0.35, 0.12) }), 1.88, 0.91, 6.5);
    const front = add(new THREE.MeshPhongMaterial({
        color: rgb(0.68, 0.24, 0.47), emissive: rgb(0.18, 0.025, 0.12),
        opacity: 0.58, transparent: true, depthWrite: false,
    }), 1.97, 0.78, 3.7);
    front.rotation.y = -0.26;

    const pointsGeometry = new THREE.BufferGeometry();
    pointsGeometry.setAttribute("position", new THREE.Float32BufferAttribute([0, 0, 0], 3));
    pointsGeometry.setAttribute("color", new THREE.Float32BufferAttribute([0.20, 0.67, 0.15], 3));
    const point = new THREE.Points(pointsGeometry, new THREE.PointsMaterial({
        vertexColors: true, size: 27, sizeAttenuation: false,
    }));
    place(point, -1.88, -0.91, 4.7);
    scene.add(point);
    add(new THREE.MeshStandardMaterial({ color: rgb(0.23, 0.57, 0.32), roughness: 0.45 }),
        0, -0.91, 4.5);
    add(new THREE.MeshBasicMaterial({ color: rgb(0.19, 0.31, 0.16), fog: false }), 1.88, -0.91, 7.3);
    const sun = new THREE.DirectionalLight(rgb(1, 0.83, 0.58), 2);
    sun.position.set(-1, 2, 4);
    scene.add(sun, new THREE.AmbientLight(rgb(0.56, 0.72, 1), 0.43));
}

/** @brief Populate the scene paired with renderThreeReferenceScene() in render_tests.cc. */
function PopulateUnlitScene(scene, camera, srgb) {
    camera.position.set(2.8, 2, 5.2);
    camera.lookAt(0, 0, 0);

    // Keep the scene inputs synchronized with renderThreeReferenceScene() in render_tests.cc.
    const group = new THREE.Group();
    group.position.set(-0.33, 0.24, 0.17);
    group.rotation.set(0.23, 0.42, -0.12);
    group.scale.set(0.9, 1.12, 0.9);
    const foreground = Box([1.45, 1.4, 1.1], [0.28, 0.75, 0.95], Checkerboard(srgb));
    foreground.rotation.set(-0.14, 0.18, 0.08);
    group.add(foreground);
    scene.add(group);

    const back = Box([1.45, 1.08, 0.92], [0.74, 0.31, 0.16]);
    back.position.set(0.43, 0.04, -0.63);
    back.rotation.set(0.08, -0.32, 0.06);
    scene.add(back);

    const floor = Box([3.9, 0.14, 2.9], [0.21, 0.24, 0.29]);
    floor.position.set(0, -0.72, 0);
    floor.rotation.y = 0.12;
    scene.add(floor);
}

/** @brief Exercise sharp, rough and tinted transmission using the native fixture's inputs. */
function PopulateFrostedGlassScene(scene, camera) {
    camera.position.set(0, 0, 5);
    camera.lookAt(0, 0, 0);
    const edge = 64;
    const chart = new Uint8Array(edge * edge * 4);
    for (let y = 0; y < edge; ++y) {
        const bandY = Math.min(y, edge - 1 - y);
        for (let x = 0; x < edge; ++x) {
            const stripe = Math.floor(x / 8) % 2;
            const check = (Math.floor(x / 4) + Math.floor(bandY / 4)) % 2;
            chart.set([40 + 150 * stripe + 35 * check, 40 + 5 * bandY + 40 * stripe,
                220 - 90 * stripe - 60 * check, 255], (y * edge + x) * 4);
        }
    }
    const map = new THREE.DataTexture(chart, edge, edge);
    map.minFilter = map.magFilter = THREE.LinearFilter;
    map.needsUpdate = true;
    const background = new THREE.Mesh(new THREE.PlaneGeometry(9, 7), new THREE.MeshBasicMaterial({ map }));
    background.position.z = -2;
    scene.add(background);

    const plane = new THREE.PlaneGeometry(1.4, 1.0);
    const roughness = [0.02, 0.35, 0.65, 0.80];
    const ior = [1.5, 1.5, 1.5, 1.18];
    const thickness = [0.35, 0.35, 0.5, 0.65];
    for (let index = 0; index < roughness.length; ++index) {
        const glass = new THREE.MeshPhysicalMaterial({
            roughness: roughness[index], transmission: 1, ior: ior[index],
            thickness: thickness[index], specularIntensity: 0,
        });
        if (index >= 2) {
            glass.attenuationDistance = 1.25;
            glass.attenuationColor.setRGB(0.55, 0.8, 1);
        }
        const panel = new THREE.Mesh(plane, glass);
        panel.position.set(index % 2 === 0 ? -0.78 : 0.78, index < 2 ? 0.56 : -0.56, 0);
        if (index === 3) panel.rotation.y = 0.18;
        scene.add(panel);
    }
}

/**
 * @brief Profile the native glass fixture's optical modes and uniform background variant.
 * @param {boolean} lighting Whether to add the lights used by the native lit benchmark.
 * @param {boolean} capture Whether to return the centered uniform fixture after timing.
 * @return {Promise<object>} Driver timings without pixel transfer in the timed intervals.
 */
export async function BenchmarkGlass(lighting, capture) {
    const { ProfileOffscreenFrames } = await import("/wide-lines-bench.mjs");
    const { ProfileCompletedFrames } = await import("/frame-completion.mjs");
    const width = 1280, height = 960, samples = 21, warmup = 7, frameSamples = 100;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    renderer.toneMapping = THREE.NoToneMapping;
    renderer.outputColorSpace = THREE.LinearSRGBColorSpace;
    renderer.setClearColor(new THREE.Color().setRGB(0.035, 0.055, 0.08), 1);
    const target = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const hdr = new THREE.WebGLRenderTarget(width, height, { type: THREE.HalfFloatType });
    const output = new OutputPass();
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera(48, width / height, 0.1, 50);
    PopulateFrostedGlassScene(scene, camera);
    if (lighting) {
        // Match the native benchmark's light intensities, colors and positions.
        scene.add(new THREE.AmbientLight(new THREE.Color(0.75, 0.85, 1), 0.3));
        const key = new THREE.DirectionalLight(new THREE.Color(1, 0.85, 0.65), 1.6);
        key.position.set(2, 3, 4);
        scene.add(key);
    }
    const panes = scene.children.filter(mesh => mesh.material?.isMeshPhysicalMaterial);
    const roughness = panes.map(({ material }) => material.roughness);
    const rgba = new Uint8Array(width * height * 4);
    const gl = renderer.getContext();
    const render = () => {
        renderer.setRenderTarget(hdr);
        renderer.render(scene, camera);
        // Match the native HDR working attachment and full-coverage RGBA8 output.
        renderer.autoClear = false;
        output.render(renderer, target, hdr);
        renderer.autoClear = true;
    };
    const read = () => renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
    const modes = ["Opaque PBR", "Alpha blended PBR", "Clear glass", "Frosted glass"];
    const timings = [];
    /** @brief Capture GPU and completed-frame timings for the current fixture configuration. */
    const profile = async (name) => {
        for (let i = 0; i < warmup; ++i) {
            render();
            read();
        }
        const stages = await ProfileOffscreenFrames(gl, render, read, samples);
        const completion = await ProfileCompletedFrames(gl, index => {
            camera.position.x = (index % 16 - 8) / 128;
            camera.lookAt(0, 0, 0);
            render();
        }, warmup, frameSamples);
        camera.position.x = 0;
        camera.lookAt(0, 0, 0);
        timings.push({ name, ...stages, ...completion });
    };
    renderer.setRenderTarget(target);
    try {
        for (const [mode, name] of modes.entries()) {
            // Keep the scene and target immutable while selecting the fragment and blend paths.
            for (const [i, { material }] of panes.entries()) {
                material.transmission = mode >= 2 ? 1 : 0;
                material.roughness = mode === 2 ? 0.02 : roughness[i];
                material.transparent = mode === 1;
                material.opacity = mode === 1 ? 0.58 : 1;
                material.needsUpdate = true;
            }
            await profile(name);
        }
        // The same opaque clear now fills the whole backdrop instead of the patterned chart.
        scene.remove(scene.children[0]);
        await profile("Uniform opaque backdrop");
        let frame;
        if (capture) {
            // GPU wait timings are complete. Export only the centered, top-down comparison frame.
            render();
            read();
            const pixels = new Uint8Array(width * height * 3);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const first = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(first, first + 3), (y * width + x) * 3);
                }
            }
            frame = { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
        }
        return { width, height, samples, frameSamples, revision: THREE.REVISION, timings, frame };
    } finally {
        output.dispose();
        hdr.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Create the native comparison triangles at the given linear light intensity. */
function OutputFixture(output, intensity) {
    const scene = new THREE.Scene();
    scene.background = new THREE.Color().setRGB(0.035, 0.055, 0.08);
    const camera = new THREE.PerspectiveCamera(48, output.width / output.height, 0.1, 50);
    camera.position.z = 5;
    const triangle = (positions, color) => {
        const geometry = new THREE.BufferGeometry();
        geometry.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
        scene.add(new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({
            color: new THREE.Color().setRGB(...color).multiplyScalar(intensity),
        })));
    };
    triangle([-1.72, -1.30, 0, 1.74, -0.63, 0, -1.08, 1.41, 0], [0.94, 0.82, 0.35]);
    triangle([-1.56, -0.42, 0.2, 1.39, -1.14, 0.2, 0.88, 1.26, 0.2], [0.15, 0.62, 0.97]);
    triangle([0.48, 0.61, 0.4, 1.42, 0.62, 0.4, 1.39, 1.34, 0.4], [0.97, 0.19, 0.1]);
    return { scene, camera };
}

/**
 * @brief Upload a top-down native capture as linear bytes in WebGL texture row order.
 * @param {object} input Reference RGB pixels and dimensions.
 * @param {THREE.WebGLRenderTarget} output Expected physical dimensions of the comparison.
 * @return {THREE.DataTexture} RGBA8 input for a shader-only comparison.
 */
function SharedPostTexture(input, output) {
    const { width, height, pixels } = input;
    if (width !== output.width || height !== output.height || pixels.length !== width * height * 3) {
        throw new Error("Shared post-process input size must match the fixture");
    }
    const rgba = new Uint8Array(width * height * 4);
    for (let y = 0; y < height; ++y) {
        for (let x = 0; x < width; ++x) {
            const from = (y * width + x) * 3;
            const target = ((height - 1 - y) * width + x) * 4;
            rgba.set([pixels[from], pixels[from + 1], pixels[from + 2], 255], target);
        }
    }
    const texture = new THREE.DataTexture(rgba, width, height);
    texture.minFilter = texture.magFilter = THREE.LinearFilter;
    texture.needsUpdate = true;
    return texture;
}

/** @brief Render the native triangle fixture using the unmodified r187 FXAA shader. */
function RenderFxaa(renderer, output, enabled, sharedInput) {
    const { scene, camera } = OutputFixture(output, 1);
    if (!enabled) {
        renderer.setRenderTarget(output);
        renderer.render(scene, camera);
        return;
    }
    // A shared native input isolates shader differences from the triangle rasterization.
    let source;
    let texture;
    if (sharedInput) {
        texture = SharedPostTexture(sharedInput, output);
    } else {
        source = new THREE.WebGLRenderTarget(output.width, output.height);
        renderer.setRenderTarget(source);
        renderer.render(scene, camera);
        texture = source.texture;
    }
    DrawFxaa(renderer, output, texture);
    if (source) source.dispose();
    else texture.dispose();
}

/** @brief Apply the pinned FXAA pass to a rendered color buffer. */
function DrawFxaa(renderer, output, texture) {
    const fxaa = new THREE.ShaderMaterial({
        uniforms: { tDiffuse: { value: texture },
            resolution: { value: new THREE.Vector2(1 / output.width, 1 / output.height) } },
        vertexShader: FXAAShader.vertexShader,
        fragmentShader: FXAAShader.fragmentShader,
        depthTest: false, depthWrite: false,
    });
    const geometry = new THREE.PlaneGeometry(2, 2);
    const fullscreen = new THREE.Mesh(geometry, fxaa);
    renderer.setRenderTarget(output);
    renderer.render(fullscreen, new THREE.OrthographicCamera(-1, 1, 1, -1, 0, 1));
    geometry.dispose();
    fxaa.dispose();
}

/**
 * @brief Run the real AfterimagePass over the native runner's time-ordered color fixture.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB contact sheet.
 */
function CaptureAfterimage() {
    const width = 96;
    const height = 64;
    const captures = [0, 2, 4, 8, 11, 15];
    const data = new Uint8Array(width * height * 4);
    const texture = new THREE.DataTexture(data, width, height);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const output = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const pass = new AfterimagePass(0.72);
    pass.setSize(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * captures.length * 3);

    // Populate the same rectangles as Canvas2D, reversing rows for the WebGL input upload.
    const fill = (x, y, w, h, color) => {
        for (let row = y; row < y + h; ++row) {
            for (let col = x; col < x + w; ++col) {
                data.set(color, ((height - row - 1) * width + col) * 4);
            }
        }
    };
    try {
        for (let frame = 0; frame <= captures.at(-1); ++frame) {
            fill(0, 0, width, height, [7, 12, 18, 255]);
            if (frame < 7) {
                fill(5 + frame * 12, 12 + (frame % 2) * 6, 15, 12, [241, 137, 22, 255]);
                fill(78 - frame * 10, 40, 12, 10, [36, 199, 235, 255]);
            }
            texture.needsUpdate = true;
            pass.render(renderer, output, { texture });
            const capture = captures.indexOf(frame);
            if (capture < 0) continue;
            renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    const to = ((capture * height + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js AfterimagePass frames failed");
        }
        return { width, height: height * captures.length, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        pass.dispose();
        output.dispose();
        texture.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render three depth planes through the pinned Three.js BokehPass.
 * @param {boolean} orthographic Select the reference's orthographic depth conversion.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB capture.
 */
function CaptureBokeh(orthographic) {
    const width = 256;
    const height = 144;
    const aspect = width / height;
    const scene = new THREE.Scene();
    const camera = orthographic
        ? new THREE.OrthographicCamera(-2 * aspect, 2 * aspect, 2, -2, 0.5, 30)
        : new THREE.PerspectiveCamera(45, aspect, 0.5, 30);
    for (const [plane, rgb] of [[246, 132, 38], [82, 218, 116], [47, 154, 248]].entries()) {
        const distance = 3 * (plane + 1);
        const halfHeight = orthographic ? 2 : distance * Math.tan(Math.PI / 8);
        const material = new THREE.MeshBasicMaterial({
            color: new THREE.Color().setRGB(...rgb.map(channel => channel / 255)),
        });
        for (let stripe = 0; stripe < 7; ++stripe) {
            const x = 16 + plane * 80 + stripe * 10;
            const top = 31 + (stripe % 2) * 13;
            const base = 108 - plane * 6;
            const geometry = new THREE.PlaneGeometry(12 / width * halfHeight * aspect,
                (base - top) * 2 / height * halfHeight);
            const mesh = new THREE.Mesh(geometry, material);
            mesh.position.set(((x + 3) * 2 / width - 1) * halfHeight * aspect,
                (1 - (top + base) / height) * halfHeight, -distance);
            scene.add(mesh);
        }
    }
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const source = new THREE.WebGLRenderTarget(width, height);
    const output = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const pass = new BokehPass(scene, camera, { focus: 6, aperture: 0.028, maxblur: 0.08 });
    // The r187 shader includes the orthographic path, but BokehPass defaults to perspective.
    pass.materialBokeh.defines.PERSPECTIVE_CAMERA = orthographic ? 0 : 1;
    pass.setSize(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3);
    try {
        renderer.setClearColor(new THREE.Color().setRGB(7 / 255, 12 / 255, 18 / 255), 1);
        renderer.setRenderTarget(source);
        renderer.render(scene, camera);
        pass.render(renderer, output, source);
        renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js BokehPass frame failed");
        }
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const from = ((height - y - 1) * width + x) * 4;
                pixels.set(rgba.subarray(from, from + 3), (y * width + x) * 3);
            }
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        pass.dispose();
        output.dispose();
        source.dispose();
        const materials = new Set();
        for (const mesh of scene.children) {
            mesh.geometry.dispose();
            materials.add(mesh.material);
        }
        for (const material of materials) material.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Run the pinned UnrealBloomPass over the HDR fixture and apply its final OutputPass.
 * @param {boolean} wide Enable the widest radius and independently tinted Gaussian levels.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB capture.
 */
function CaptureUnrealBloom(wide) {
    const width = 257;
    const height = 145;
    const data = new Uint16Array(width * height * 4);
    // Upload the same composited scene-linear values as the native CanvasView. WebGL texture row
    // zero corresponds to the bottom of the frame.
    const fill = (x, y, w, h, rgb) => {
        const color = [...rgb, 1].map(THREE.DataUtils.toHalfFloat);
        for (let py = y; py < y + h; ++py) {
            for (let px = x; px < x + w; ++px) {
                data.set(color, ((height - py - 1) * width + px) * 4);
            }
        }
    };
    fill(0, 0, width, height, [0.025, 0.038, 0.055]);
    fill(40, 48, 18, 16, [3.0, 1.1, 0.23]);
    fill(110, 81, 11, 22, [0.32, 1.42, 4.2]);
    fill(79, 35, 4, 4, [4.0, 2.0, 1.7]);
    fill(163, 45, 21, 18, [0.84, 0.84, 0.84]);
    fill(199, 73, 21, 18, [0.855, 0.855, 0.855]);
    fill(225, 103, 14, 16, [0.91, 0.91, 0.91]);
    const texture = new THREE.DataTexture(data, width, height, THREE.RGBAFormat, THREE.HalfFloatType);
    texture.needsUpdate = true;
    const upload = new THREE.ShaderMaterial({
        vertexShader: CopyShader.vertexShader,
        fragmentShader: CopyShader.fragmentShader,
        uniforms: { tDiffuse: { value: texture }, opacity: { value: 1 } },
        depthTest: false,
        depthWrite: false,
    });
    const quad = new FullScreenQuad(upload);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    renderer.toneMapping = THREE.ReinhardToneMapping;
    renderer.toneMappingExposure = 0.85;
    const source = new THREE.WebGLRenderTarget(width, height, {
        type: THREE.HalfFloatType, depthBuffer: false,
    });
    const output = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const bloom = new UnrealBloomPass(new THREE.Vector2(width, height), 0.85, wide ? 1 : 0, 0.85);
    if (wide) {
        bloom.bloomTintColors = [[1, 0.65, 0.9], [0.6, 1, 0.9], [0.8, 0.9, 1],
            [1, 0.55, 0.35], [0.5, 0.8, 1]].map(rgb => new THREE.Vector3(...rgb));
    }
    const transform = new OutputPass();
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3);
    try {
        renderer.setRenderTarget(source);
        quad.render(renderer);
        bloom.render(renderer, null, source, 0, false);
        transform.render(renderer, output, source);
        renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js UnrealBloomPass frame failed");
        }
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const from = ((height - y - 1) * width + x) * 4;
                pixels.set(rgba.subarray(from, from + 3), (y * width + x) * 3);
            }
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        transform.dispose();
        bloom.dispose();
        quad.dispose();
        upload.dispose();
        texture.dispose();
        source.dispose();
        output.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render the three-triangle fixture through the original SMAAPass.
 * @param {?object} sharedInput Optional identical unfiltered native triangle pixels.
 * @return {Promise<{width: number, height: number, revision: string, pixels: number[]}>} RGB frame.
 */
async function CaptureSmaa(sharedInput) {
    const width = 320;
    const height = 240;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const source = new THREE.WebGLRenderTarget(width, height);
    const output = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const sharedTexture = sharedInput ? SharedPostTexture(sharedInput, output) : null;
    const { scene, camera } = OutputFixture(source, 1);
    const pass = new SMAAPass();
    pass.setSize(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3);
    try {
        // The original pass initializes lookup images asynchronously.
        const lookups = [pass._areaTexture, pass._searchTexture];
        await Promise.all(lookups.map(texture => texture.image.decode()));
        for (const texture of lookups) texture.needsUpdate = true;
        if (!sharedTexture) {
            renderer.setRenderTarget(source);
            renderer.render(scene, camera);
        }
        pass.render(renderer, output, sharedTexture ? { texture: sharedTexture } : source);
        renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js SMAAPass frame failed");
        }
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const from = ((height - y - 1) * width + x) * 4;
                pixels.set(rgba.subarray(from, from + 3), (y * width + x) * 3);
            }
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        pass.dispose();
        output.dispose();
        source.dispose();
        sharedTexture?.dispose();
        for (const mesh of scene.children) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        renderer.dispose();
    }
}

/**
 * @brief Capture the original LUTPass on identical byte colors and authored volumes.
 * @return {Promise<{width: number, height: number, revision: string, pixels: number[]}>} Grading atlas.
 */
async function CaptureColorLut() {
    const width = 224;
    const tile = 22;
    const swatches = [
        [15, 32, 64], [226, 53, 33], [33, 191, 173], [234, 222, 31],
        [119, 161, 217], [89, 75, 160], [176, 110, 43], [255, 255, 255],
    ];
    const [cubeText, gridText] = await Promise.all(
        ["/color-grade.cube", "/color-grade.3dl"].map(async (path) => {
            const response = await fetch(path);
            if (!response.ok) throw new Error("Missing grading fixture " + path);
            return response.text();
        }),
    );
    const cube = new LUTCubeLoader().setType(THREE.FloatType).parse(cubeText).texture3D;
    const grid = new LUT3dlLoader().parse(gridText).texture3D;
    const strip = new Uint8ClampedArray(32);
    for (let b = 0; b < 2; ++b) {
        for (let g = 0; g < 2; ++g) {
            for (let r = 0; r < 2; ++r) {
                strip.set([255 - 180 * r, 25 + 120 * g, 20 + 170 * b, 255],
                    ((b * 2 + g) * 2 + r) * 4);
            }
        }
    }
    const image = new LUTImageLoader().parse(strip, 2).texture3D;
    const rgba = new Uint8Array(width * tile * 4);
    const pixels = new Uint8Array(width * tile * 6 * 3);
    for (let y = 0; y < tile; ++y) {
        for (let x = 0; x < width; ++x) {
            const value = swatches[Math.floor(x / 28)];
            rgba.set([...value, 255], (y * width + x) * 4);
            pixels.set(value, (y * width + x) * 3);
        }
    }
    const data = new THREE.DataTexture(rgba.slice(), width, tile);
    data.minFilter = data.magFilter = THREE.LinearFilter;
    data.needsUpdate = true;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const output = new THREE.WebGLRenderTarget(width, tile, { depthBuffer: false });
    const scratch = new THREE.WebGLRenderTarget(width, tile, { depthBuffer: false });
    const first = new LUTPass({ lut: cube });
    const second = new LUTPass({ lut: image, intensity: 0.625 });
    const rows = [[cube, 1], [cube, 0.375], [grid, 1], [image, 1], [cube, 1]];
    try {
        for (const [row, [lookup, intensity]] of rows.entries()) {
            first.lut = lookup;
            first.intensity = intensity;
            if (row === rows.length - 1) {
                first.render(renderer, scratch, { texture: data });
                second.render(renderer, output, scratch);
            } else {
                first.render(renderer, output, { texture: data });
            }
            renderer.readRenderTargetPixels(output, 0, 0, width, tile, rgba);
            for (let y = 0; y < tile; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((tile - y - 1) * width + x) * 4;
                    const to = (((row + 1) * tile + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js LUTPass fixture failed");
        }
        return { width, height: tile * 6, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        first.dispose();
        second.dispose();
        for (const volume of [cube, grid, image]) volume.dispose();
        scratch.dispose();
        output.dispose();
        data.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Replace the filter rotation texture with the native test's deterministic phase pattern.
 * @param {THREE.DataTexture} noise RGBA8 repeating phase texture owned by the reference pass.
 */
function MatchGtaoDenoisePhase(noise) {
    const data = noise.image.data;
    for (let i = 0; i < 64 * 64; ++i) {
        let value = Math.imul(i ^ (i >>> 16), 0x7feb352d);
        value = Math.imul(value ^ (value >>> 15), 0x846ca68b);
        data[4 * i] = (value ^ (value >>> 16)) & 255;
    }
    noise.needsUpdate = true;
}

/**
 * @brief Populate the linear unlit room used by the screen-space effect fixtures.
 * @param {THREE.Scene} scene Scene receiving the new meshes.
 * @return {THREE.Mesh[]} Created fixture meshes, owned by the caller.
 */
function PopulatePostRoom(scene) {
    return [
        [[6, 0.4, 5.8], [0, -0.2, 0], [0.5, 0.53, 0.61]],
        [[6, 3, 0.25], [0, 1.25, -2], [0.43, 0.48, 0.56]],
        [[1, 0.8, 1.2], [-0.9, 0.4, 0.1], [0.65, 0.32, 0.17]],
        [[1.2, 1.25, 0.8], [0.7, 0.625, -0.5], [0.2, 0.48, 0.61]],
    ].map(([size, position, tint]) => {
        const mesh = Box(size, tint);
        mesh.position.set(...position);
        scene.add(mesh);
        return mesh;
    });
}

/**
 * @brief Capture reference occlusion outputs using the same mesh fixture and cameras.
 * @param {string} kind Name of the selected occlusion pass.
 * @param {boolean} pixelCenter Match the spiral phase input to the exact fragment center.
 * @param {boolean} stockDenoise Retain the reference's seeded noise texture for GTAO.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB8 atlas.
 */
function CaptureOcclusion(kind, pixelCenter, stockDenoise) {
    const spiral = kind === "sao";
    const horizon = kind === "gtao";
    const width = 96;
    const height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const scene = new THREE.Scene();
    const meshes = PopulatePostRoom(scene);
    const background = new THREE.Color(0.11, 0.15, 0.19);
    const cameras = [new THREE.PerspectiveCamera(42, width / height, 0.2, 14),
        new THREE.OrthographicCamera(-3.9, 3.9, 2.6, -2.6, 0.2, 14)];
    const modes = spiral ? SAOPass.OUTPUT : horizon ? GTAOPass.OUTPUT : SSAOPass.OUTPUT;
    const outputs = spiral ? [modes.Default, modes.SAO, modes.SAO, modes.Normal]
        : horizon ? [modes.Default, modes.AO, modes.Denoise, modes.Depth, modes.Normal, modes.AO]
        : [modes.Default, modes.SSAO, modes.Blur, modes.Depth, modes.Normal];
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * cameras.length * outputs.length * 3);
    try {
        for (const [cameraIndex, camera] of cameras.entries()) {
            camera.position.set(3.6, 2.8, 5.5);
            camera.lookAt(0, 0.3, 0);
            const composer = new EffectComposer(renderer, new THREE.WebGLRenderTarget(width, height));
            let pass;
            if (spiral) {
                pass = new SAOPass(scene, camera, new THREE.Vector2(width, height));
                if (pixelCenter) {
                    // Interpolated UV rounding changes the sine hash. Align only its input.
                    pass.saoMaterial.fragmentShader = pass.saoMaterial.fragmentShader.replace(
                        "rand( vUv + randomSeed )", "rand( gl_FragCoord.xy / size + randomSeed )");
                }
                Object.assign(pass.params, {
                    saoBias: 0.35, saoIntensity: 0.16, saoScale: 2.4, saoKernelRadius: 28,
                    saoMinResolution: 0.0025, saoBlurRadius: 5, saoBlurStdDev: 2.7,
                    saoBlurDepthCutoff: 0.02,
                });
            } else {
                const savedRandom = Math.random;
                let state = 0x12a3f7bc;
                try {
                    Math.random = () => ((state = (Math.imul(1664525, state) + 1013904223) >>> 0) / 2**32);
                    if (horizon) {
                        const screen = camera.isOrthographicCamera;
                        pass = new GTAOPass(scene, camera, width, height, undefined, {
                            radius: screen ? 0.2 : 0.85, distanceExponent: 0.9, thickness: 0.80,
                            distanceFallOff: 0.65, scale: 1.3, samples: screen ? 32 : 18,
                            screenSpaceRadius: screen,
                        }, {
                            lumaPhi: 2, depthPhi: 0.5, normalPhi: 6, radius: 5,
                            rings: 2.25, radiusExponent: 1.6, samples: 15,
                        });
                    } else {
                        pass = new SSAOPass(scene, camera, width, height, 32);
                    }
                } finally {
                    Math.random = savedRandom;
                }
                // Select the shader's orthographic depth branch for both reference passes.
                pass.depthRenderMaterial.defines.PERSPECTIVE_CAMERA = camera.isPerspectiveCamera ? 1 : 0;
                if (horizon) {
                    pass.blendIntensity = 0.70;
                    if (!stockDenoise) MatchGtaoDenoisePhase(pass.pdNoiseTexture);
                } else {
                    pass.ssaoMaterial.defines.PERSPECTIVE_CAMERA = camera.isPerspectiveCamera ? 1 : 0;
                    pass.kernelRadius = 1.1;
                    pass.minDistance = 0.004;
                    pass.maxDistance = 0.12;
                }
            }
            try {
                composer.renderToScreen = false;
                composer.addPass(new RenderPass(scene, camera));
                composer.addPass(pass);
                for (const [outputIndex, mode] of outputs.entries()) {
                    // WebGLRenderer encodes clear colors for the target bound when they are set.
                    renderer.setRenderTarget(composer.readBuffer);
                    renderer.setClearColor(background, 1);
                    if (spiral) {
                        pass.params.output = mode;
                        pass.params.saoBlur = outputIndex !== 1;
                    } else {
                        pass.output = mode;
                        if (horizon && outputIndex === 5) {
                            pass.setSceneClipBox(new THREE.Box3(new THREE.Vector3(-1.6, -0.5, -1),
                                new THREE.Vector3(-0.30, 1.6, 1.2)));
                        }
                    }
                    composer.render(0);
                    renderer.readRenderTargetPixels(composer.readBuffer, 0, 0, width, height, rgba);
                    const row = cameraIndex * outputs.length + outputIndex;
                    for (let y = 0; y < height; ++y) {
                        for (let x = 0; x < width; ++x) {
                            const from = ((height - y - 1) * width + x) * 4;
                            pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                        }
                    }
                }
                if (renderer.getContext().getError() !== 0) {
                    throw new Error("Reading the stock occlusion pass failed");
                }
            } finally {
                renderer.setRenderTarget(null);
                pass.noiseTexture?.dispose();
                if (horizon) {
                    // The reference dispose omits these shader materials.
                    pass.gtaoMaterial.dispose();
                    pass.blendMaterial.dispose();
                }
                pass.dispose();
                composer.dispose();
            }
        }
        return { width, height: height * cameras.length * outputs.length, revision: THREE.REVISION,
            pixels: Array.from(pixels) };
    } finally {
        for (const mesh of meshes) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        renderer.dispose();
    }
}

/**
 * @brief Capture the stock SSR ray, filter and diagnostics using the unlit room fixture.
 * @param {boolean} stockDepth Keep the reference's default depth component precision.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB8 atlas.
 */
function CaptureSsr(stockDepth) {
    const width = 96, height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    const scene = new THREE.Scene();
    const meshes = PopulatePostRoom(scene);
    scene.background = new THREE.Color(0, 0, 0);
    const cameras = [new THREE.PerspectiveCamera(42, width / height, 0.2, 14),
        new THREE.OrthographicCamera(-3.9, 3.9, 2.6, -2.6, 0.2, 14)];
    const mode = SSRPass.OUTPUT;
    const outputs = [mode.Beauty, mode.Default, mode.SSR, mode.SSR, mode.Depth, mode.Normal,
        mode.Default, mode.Default, mode.Default, mode.Metalness, mode.Default, mode.Default];
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * cameras.length * outputs.length * 3);
    try {
        for (const [cameraIndex, camera] of cameras.entries()) {
            camera.position.set(3.6, 2.8, 5.5);
            camera.lookAt(0, 0.3, 0);
            const pass = new SSRPass({ renderer, scene, camera, width, height });
            const composer = new EffectComposer(renderer, new THREE.WebGLRenderTarget(width, height));
            // The pass defaults the two shaders to perspective even for orthographic cameras.
            if (!camera.isPerspectiveCamera) {
                delete pass.ssrMaterial.defines.PERSPECTIVE_CAMERA;
            }
            pass.depthRenderMaterial.defines.PERSPECTIVE_CAMERA = camera.isPerspectiveCamera ? 1 : 0;
            if (!stockDepth) {
                pass.beautyRenderTarget.depthTexture.type = THREE.FloatType;
                // Use exact pixel centers for the trace's depth lookup at reduced resolution.
                pass.ssrMaterial.fragmentShader = pass.ssrMaterial.fragmentShader
                    .replace("float getDepth( const in vec2 uv ) {", `
                        vec4 ReadSsrTexel(highp sampler2D source, vec2 uv) {
                            ivec2 size = textureSize(source, 0);
                            return texelFetch(source, clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1), 0);
                        }
                        float getDepth( const in vec2 uv ) {`)
                    .replace("texture2D( tDepth, uv )", "ReadSsrTexel( tDepth, uv )")
                    .replace("texture2D( tNormal, uv )", "ReadSsrTexel( tNormal, uv )")
                    .replace("texture2D(tDiffuse,uv)", "ReadSsrTexel(tDiffuse,uv)")
                    .replace("float depth = getDepth( vUv );", "vec2 centerUv = gl_FragCoord.xy / resolution; float depth = getDepth( centerUv );")
                    .replace("getViewPosition( vUv, depth, clipW )", "getViewPosition( centerUv, depth, clipW )")
                    .replace("void main(){", "void main(){ gl_FragColor = vec4(0.0);");
            }
            Object.assign(pass, { opacity: 0.9, maxDistance: 3.2, thickness: 0.035 });
            try {
                composer.renderToScreen = false;
                composer.addPass(pass);
                for (const [index, output] of outputs.entries()) {
                    pass.output = output;
                    pass.blur = index !== 2;
                    const scale = index === 6 ? 0.5 : 1;
                    if (pass.resolutionScale !== scale) pass.resolutionScale = scale;
                    pass.infiniteThick = index === 7;
                    pass.distanceAttenuation = index !== 7;
                    pass.fresnel = index !== 7;
                    if (index === 8) pass.selects = [meshes[0]];
                    if (index === 10) {
                        // Seed the first bounce with the current beauty to match the native history policy.
                        pass.selects = null;
                        pass.copyMaterial.uniforms.tDiffuse.value = pass.beautyRenderTarget.texture;
                        pass.copyMaterial.blending = THREE.NoBlending;
                        pass._renderPass(renderer, pass.copyMaterial, pass.prevRenderTarget);
                        pass.bouncing = true;
                    }
                    composer.render(0);
                    renderer.readRenderTargetPixels(composer.readBuffer, 0, 0, width, height, rgba);
                    const row = cameraIndex * outputs.length + index;
                    for (let y = 0; y < height; ++y) {
                        for (let x = 0; x < width; ++x) {
                            const from = ((height - y - 1) * width + x) * 4;
                            const to = ((row * height + y) * width + x) * 3;
                            // Standalone WebGL SSR displays straight color. Compare its layer over black.
                            const coverage = output === mode.SSR ? rgba[from + 3] / 255 : 1;
                            for (let c = 0; c < 3; ++c) {
                                pixels[to + c] = Math.round(rgba[from + c] * coverage);
                            }
                        }
                    }
                }
                if (renderer.getContext().getError() !== 0) {
                    throw new Error("Reading the reference SSR pass failed");
                }
            } finally {
                renderer.setRenderTarget(null);
                pass.ssrMaterial.dispose();
                pass.dispose();
                composer.dispose();
            }
        }
        return { width, height: height * cameras.length * outputs.length, revision: THREE.REVISION,
            pixels: Array.from(pixels) };
    } finally {
        for (const mesh of meshes) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        renderer.dispose();
    }
}

/**
 * @brief Capture the reference Reflector with off-camera objects and a transformed mirror plane.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB8 atlas.
 */
function CapturePlanarReflection() {
    const width = 128, height = 96;
    const scene = new THREE.Scene();
    scene.background = new THREE.Color(0.06, 0.075, 0.10);
    const meshes = [
        [[0.8, 0.62, 0.68], [0.78, 0.88, 1.25], [0.85, 0.34, 0.08]],
        [[0.78, 0.62, 0.68], [-0.63, 1.75, 5.65], [0.95, 0.10, 0.82]],
        [[0.96, 0.83, 0.42], [0.05, 1.3, -0.58], [0.08, 0.84, 0.09]],
        [[6, 0.18, 7], [0, -0.19, 1], [0.27, 0.33, 0.39]],
    ].map(([size, position, color]) => {
        const mesh = Box(size, color);
        mesh.position.set(...position);
        scene.add(mesh);
        return mesh;
    });
    const geometry = new THREE.PlaneGeometry(3.25, 2.27);
    meshes[2].frustumCulled = false;
    const mirror = new Reflector(geometry, {
        color: new THREE.Color(0.5, 0.5, 0.5), textureWidth: width, textureHeight: height,
        multisample: 0,
    });
    mirror.position.set(0, 1.35, 0);
    const perspective = new THREE.PerspectiveCamera(43, width / height, 0.15, 16);
    perspective.position.set(0, 1.4, 4.4);
    perspective.lookAt(0, 1.3, 0);
    const ortho = new THREE.OrthographicCamera(-2.25, 2.25, 1.6875, -1.6875, 0.15, 16);
    ortho.position.set(0.62, 1.7, 4.4);
    ortho.lookAt(0, 1.3, 0);
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 4 * 3);
    try {
        for (let row = 0; row < 4; ++row) {
            if (row === 1) scene.add(mirror);
            if (row === 2) {
                mirror.getRenderTarget().setSize(width / 2, height / 2);
                mirror.material.uniforms.color.value.setRGB(0.32, 0.55, 0.72);
            }
            if (row === 3) {
                mirror.getRenderTarget().setSize(width, height);
                mirror.material.uniforms.color.value.setRGB(0.5, 0.5, 0.5);
                mirror.rotation.y = 0.20;
                mirror.scale.set(1.08, 0.93, 1.15);
            }
            renderer.setRenderTarget(target);
            renderer.render(scene, row === 3 ? ortho : perspective);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the reference planar reflection failed");
        }
        return { width, height: 4 * height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        renderer.setRenderTarget(null);
        for (const mesh of meshes) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        mirror.dispose();
        geometry.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Read the unmodified r187 ground reflector at six depth and opacity settings.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB8 atlas.
 */
function CaptureDepthMirror() {
    const width = 128, height = 96;
    const scene = new THREE.Scene();
    scene.background = new THREE.Color(0.065, 0.09, 0.12);
    const meshes = [
        [[10, 0.16, 12], [0, -0.12, 0], [0.18, 0.24, 0.30]],
        [[0.94, 0.72, 0.85], [-1.10, 0.52, -1.42], [0.91, 0.05, 0.62]],
        [[0.94, 0.90, 0.85], [1.18, 1.30, -1.48], [0.15, 0.88, 0.08]],
    ].map(([extent, position, tint]) => {
        const mesh = Box(extent, tint);
        mesh.position.set(...position);
        scene.add(mesh);
        return mesh;
    });
    const mirror = new ReflectorForSSRPass(new THREE.PlaneGeometry(8, 10), {
        color: new THREE.Color(0.5, 0.5, 0.5),
        useDepthTexture: true,
        textureWidth: width,
        textureHeight: height,
        resolution: new THREE.Vector2(width, height),
    });
    mirror.rotation.x = -Math.PI / 2;
    scene.add(mirror);
    scene.updateMatrixWorld();
    const camera = new THREE.PerspectiveCamera(45, width / height, 0.15, 24);
    camera.position.set(0, 2.7, 5.35);
    camera.lookAt(0, 0.3, -1.25);
    camera.updateMatrixWorld();
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 6 * 3);
    const rows = [
        [4, false, false, 1],
        [4, false, false, 1],
        [4, true, false, 1],
        [4, true, true, 1],
        [0.68, false, false, 1],
        [4, true, false, 0.5],
    ];
    try {
        for (let row = 0; row < rows.length; ++row) {
            const [range, attenuation, fresnel, scale] = rows[row];
            mirror.maxDistance = range;
            mirror.opacity = 0.8;
            mirror.distanceAttenuation = attenuation;
            mirror.fresnel = fresnel;
            mirror.getRenderTarget().setSize(width * scale, height * scale);
            renderer.setRenderTarget(target);
            mirror.visible = false;
            // The reference SSRPass captures the reflected view before drawing the beauty scene.
            if (row > 0) {
                mirror.doRender(renderer, scene, camera);
                mirror.visible = true;
            }
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the reference depth-fading mirror failed");
        }
        return { width, height: rows.length * height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        renderer.setRenderTarget(null);
        for (const mesh of meshes) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        mirror.geometry.dispose();
        mirror.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Run the matching application shader using Three.js r187's stock stack and ShaderPass.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB8 atlas.
 */
function CaptureCustomShaderPass() {
    const width = 96, height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    renderer.setClearColor(0, 0);
    const target = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const composer = new EffectComposer(renderer, target);
    composer.renderToScreen = false;
    const makeTexture = (bytes, w, h) => {
        const image = new THREE.DataTexture(bytes, w, h);
        image.needsUpdate = true;
        return image;
    };
    const basePixels = new Uint8Array(width * height * 4);
    // Byte-authored input matches the retained Native Canvas2D image before either shader runs.
    for (const [[x, y, w, h], [r, g, b, a]] of [
        [[7, 5, 40, 20], [0.16, 0.48, 0.8, 1]],
        [[30, 26, 62, 29], [0.72, 0.24, 0.08, 0.5]],
        [[5, 49, 19, 11], [0.125, 0.25, 0.45, 0.75]],
    ]) {
        const rgba = [r * a, g * a, b * a, a].map(value => Math.round(value * 255));
        for (let row = y; row < y + h; ++row) {
            for (let col = x; col < x + w; ++col) {
                basePixels.set(rgba, (row * width + col) * 4);
            }
        }
    }
    const base = makeTexture(basePixels, width, height);
    const inks = [[16, 64, 128, 224], [208, 144, 80, 32], [96, 240, 32, 176]].map((values, channel) => {
        const pixels = new Uint8Array(16);
        for (const [index, value] of values.entries()) {
            pixels[index * 4 + channel] = value;
            pixels[index * 4 + 3] = 255;
        }
        return makeTexture(pixels, 2, 2);
    });
    const vertexShader = `
        varying vec2 texcoord;
        uniform float reflectX;
        void main() {
            texcoord = vec2(mix(uv.x, 1.0 - uv.x, reflectX), 1.0 - uv.y);
            gl_Position = vec4(position.xy, 0.0, 1.0);
        }`;
    const initial = new ShaderPass({
        uniforms: { sourceImage: { value: null }, reflectX: { value: 0 } },
        vertexShader,
        fragmentShader: `
            varying vec2 texcoord;
            uniform sampler2D sourceImage;
            void main() { gl_FragColor = texture2D(sourceImage, texcoord); }`,
    });
    initial.uniforms.sourceImage.value = base;
    const makeEffect = (reflectX) => {
        const stage = new ShaderPass({
            vertexShader,
            uniforms: {
                tDiffuse: { value: null }, tAux0: { value: null }, tAux1: { value: null },
                tAux2: { value: null }, reflectX: { value: reflectX },
                effect: { value: new THREE.Vector4() }, inverseHeight: { value: 1 / height },
            },
            fragmentShader: `
                varying vec2 texcoord;
                uniform sampler2D tDiffuse, tAux0, tAux1, tAux2;
                uniform vec4 effect;
                uniform float inverseHeight;
                void main() {
                    if (effect.w > 0.5 && texcoord.x >= 0.875) discard;
                    vec2 xy = vec2(texcoord.x, 1.0 - (texcoord.y + effect.z * inverseHeight));
                    vec4 base = texture2D(tDiffuse, xy);
                    vec3 ink = vec3(texture2D(tAux0, texcoord).r, texture2D(tAux1, texcoord).g,
                                    texture2D(tAux2, texcoord).b);
                    gl_FragColor = vec4(base.bgr * effect.x + base.a * ink * effect.y, base.a);
                }`,
        });
        stage.clear = true;
        for (const [index, image] of inks.entries()) stage.uniforms["tAux" + index].value = image;
        return stage;
    };
    const primary = makeEffect(0);
    const mirror = makeEffect(1);
    const modes = [
        [null, false],
        [[0.75, 0.25, 1, 0], false],
        [[0.5, 0.38, -2, 0], false],
        [null, true],
        [[0.75, 0.25, 1, 0], true],
    ];
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * modes.length * 3);
    try {
        composer.addPass(initial);
        composer.addPass(primary);
        composer.addPass(mirror);
        mirror.uniforms.effect.value.set(0.6, 0.3, 0, 1);
        for (const [row, [uniforms, reflected]] of modes.entries()) {
            primary.enabled = !!uniforms;
            if (uniforms) primary.uniforms.effect.value.set(...uniforms);
            mirror.enabled = reflected;
            composer.render(0);
            renderer.readRenderTargetPixels(composer.readBuffer, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading Three.js ShaderPass output failed");
        }
        return { width, height: height * modes.length, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        initial.dispose();
        primary.dispose();
        mirror.dispose();
        composer.dispose();
        for (const texture of [base, ...inks]) texture.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Save two stages, reinsert the first saved texture and read each independent target.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB8 atlas.
 */
function CaptureSavePass() {
    const width = 64;
    const height = 48;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const composer = new EffectComposer(renderer, new THREE.WebGLRenderTarget(width, height));
    const scene = new THREE.Scene();
    const color = bytes => new THREE.Color(...bytes.map(byte => byte / 255));
    scene.background = color([32, 64, 96]);
    const camera = new THREE.OrthographicCamera(-32, 32, 24, -24, 0.1, 20);
    camera.position.z = 4;
    const rect = (x, y, w, h, tint) => {
        const mesh = new THREE.Mesh(new THREE.PlaneGeometry(w, h),
            new THREE.MeshBasicMaterial({ color: color(tint) }));
        mesh.position.set(x + w / 2 - width / 2, height / 2 - y - h / 2, 0);
        scene.add(mesh);
        return mesh;
    };
    const plates = [rect(5, 4, 21, 13, [192, 32, 17]), rect(30, 24, 27, 18, [16, 160, 192])];
    const save = () => new SavePass(new THREE.WebGLRenderTarget(width, height, { depthBuffer: false }));
    const raw = save();
    const bright = save();
    const restored = save();
    const lift = new ShaderPass(BrightnessContrastShader);
    lift.uniforms.brightness.value = 0.125;
    const overlay = new TexturePass(raw.renderTarget.texture);
    const lower = new ShaderPass(BrightnessContrastShader);
    lower.uniforms.brightness.value = -0.0625;
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 4 * 3);
    try {
        composer.renderToScreen = false;
        for (const pass of [new RenderPass(scene, camera), raw, lift, bright, overlay, restored, lower]) {
            composer.addPass(pass);
        }
        composer.render(0);
        const targets = [raw.renderTarget, bright.renderTarget, restored.renderTarget, composer.readBuffer];
        for (const [row, target] of targets.entries()) {
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const offset = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(offset, offset + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the stock Three.js SavePass failed");
        }
        return { width, height: 4 * height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const pass of [raw, bright, restored, lift, overlay, lower]) pass.dispose();
        for (const mesh of plates) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        composer.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Run the equivalent native Mask and ClearMask stack with the stock stencil passes.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Linear RGB8.
 */
function CaptureMask() {
    const width = 96;
    const height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    // MaskPass clears stencil itself. The composer's preservation draw must keep the color
    // already written where the stencil passed.
    renderer.autoClear = false;
    const target = new THREE.WebGLRenderTarget(width, height, { stencilBuffer: true });
    const composer = new EffectComposer(renderer, target);
    const scene = new THREE.Scene();
    scene.background = new THREE.Color(64 / 255, 128 / 255, 192 / 255);
    const camera = new THREE.OrthographicCamera(-3, 3, 2, -2, 0.1, 20);
    camera.position.z = 4;
    const cutouts = new THREE.Scene();
    // DataTexture starts at the lower edge of the WebGL image.
    const map = Texel([
        255, 255, 255, 0,   255, 255, 255, 255,
        255, 255, 255, 255, 255, 255, 255, 0,
    ], false, 2, 2);
    const plane = new THREE.Mesh(new THREE.PlaneGeometry(2.5, 2),
        new THREE.MeshBasicMaterial({ map, alphaTest: 0.5, side: THREE.DoubleSide }));
    plane.position.set(-1.25, 0.5, 0);
    cutouts.add(plane);
    const inverse = new THREE.Scene();
    const box = Box([1.5, 1.5, 0.25], [1, 1, 1]);
    box.material.opacity = 0;
    box.material.transparent = true;
    box.position.set(1.25, -0.5, 0);
    inverse.add(box);
    const paint = new ShaderPass(ColorifyShader);
    paint.uniforms.color.value.setRGB(1, 0, 0);
    const lift = new ShaderPass(BrightnessContrastShader);
    lift.uniforms.brightness.value = 0.0625;
    const lower = new ShaderPass(BrightnessContrastShader);
    lower.uniforms.brightness.value = -0.03125;
    const outside = new MaskPass(inverse, camera);
    outside.inverse = true;
    const subtract = new MaskPass(cutouts, camera);
    subtract.clear = false;
    subtract.inverse = true;
    const green = new ShaderPass(ColorifyShader);
    green.uniforms.color.value.setRGB(0, 1, 0);
    const add = new MaskPass(inverse, camera);
    add.clear = false;
    const finish = new ShaderPass(BrightnessContrastShader);
    finish.uniforms.brightness.value = 0.03125;
    try {
        composer.renderToScreen = false;
        for (const pass of [new RenderPass(scene, camera), new MaskPass(cutouts, camera),
            paint, outside, lift, new ClearMaskPass(), lower, subtract, green, add, finish]) {
            composer.addPass(pass);
        }
        composer.render(0);
        const rgba = new Uint8Array(width * height * 4);
        renderer.readRenderTargetPixels(composer.readBuffer, 0, 0, width, height, rgba);
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js mask fixture failed");
        }
        const pixels = new Uint8Array(width * height * 3);
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const offset = ((height - y - 1) * width + x) * 4;
                pixels.set(rgba.subarray(offset, offset + 3), (y * width + x) * 3);
            }
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const pass of [paint, lift, lower, green, finish]) pass.dispose();
        for (const mesh of [plane, box]) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        map.dispose();
        composer.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render both camera views and combine them through the original r187 pass.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Five-row atlas.
 */
function CaptureTransition() {
    const width = 64;
    const tile = 48;
    const poses = [0, 0.3125, 0.53, 0.72, 1];
    const scene = (background, color, size, position) => {
        const root = new THREE.Scene();
        root.background = new THREE.Color(...background);
        const mesh = new THREE.Mesh(new THREE.BoxGeometry(...size),
            new THREE.MeshBasicMaterial({ color: new THREE.Color(...color) }));
        mesh.position.set(...position);
        root.add(mesh);
        return root;
    };
    const from = scene([0.125, 0.25, 0.5], [0.875, 0.375, 0.25], [1.5, 1, 0.25], [-0.625, 0.375, 0]);
    const to = scene([0.5, 0.375, 0.125], [0.25, 0.75, 0.5], [1.25, 1.5, 0.25], [0.625, -0.25, 0]);
    const first = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.1, 20);
    const second = first.clone();
    first.position.z = 4;
    second.position.set(0.25, 0, 4);
    const red = [14, 93, 183, 247, 50, 130, 208, 27, 219, 165, 76, 110, 91, 243, 35, 152];
    const bytes = new Uint8Array(64);
    for (let y = 0; y < 4; ++y) {
        for (let x = 0; x < 4; ++x) {
            bytes.set([red[4 * y + x], 0, 0, 255], (4 * (3 - y) + x) * 4);
        }
    }
    const mask = new THREE.DataTexture(bytes, 4, 4);
    mask.needsUpdate = true;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const output = new THREE.WebGLRenderTarget(width, tile, { depthBuffer: false });
    const pass = new RenderTransitionPass(from, first, to, second);
    const rgba = new Uint8Array(width * tile * 4);
    const pixels = new Uint8Array(width * tile * poses.length * 3);
    try {
        pass.setSize(width, tile);
        pass.setTexture(mask);
        pass.setTextureThreshold(0.17);
        for (const [row, progress] of poses.entries()) {
            // The stock mixRatio counts toward the first scene. NXR progress counts toward To.
            pass.setTransition(1 - progress);
            pass.useTexture(progress >= 0.53);
            pass.render(renderer, output, null);
            renderer.readRenderTargetPixels(output, 0, 0, width, tile, rgba);
            for (let y = 0; y < tile; ++y) {
                for (let x = 0; x < width; ++x) {
                    const offset = ((tile - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(offset, offset + 3), ((row * tile + y) * width + x) * 3);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) throw new Error("Transition readback failed");
        return { width, height: tile * poses.length, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        pass.dispose();
        renderer.dispose();
        output.dispose();
        mask.dispose();
        for (const root of [from, to]) {
            root.children[0].geometry.dispose();
            root.children[0].material.dispose();
        }
    }
}

/**
 * @brief Exercise the stock r187 GlitchPass with a deterministic displacement and timeline.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Seven-row atlas.
 */
function CaptureGlitch() {
    const width = 96;
    const tile = 48;
    const frames = [0, 1, 60, 135, 136, 137];
    const data = new Uint8Array(width * tile * 4);
    const pixels = new Uint8Array(width * tile * (frames.length + 1) * 3);
    for (let y = 0; y < tile; ++y) {
        const row = Math.floor(y / 8);
        for (let x = 0; x < width; ++x) {
            const column = Math.floor(x / 8);
            const rgb = [(29 * column + 53 * row + 17) % 211, (71 * column + 37 * row + 23) % 197,
                (13 * column + 89 * row + 41) % 223];
            data.set([...rgb, 255], ((tile - y - 1) * width + x) * 4);
            pixels.set(rgb, (y * width + x) * 3);
        }
    }
    const texture = new THREE.DataTexture(data, width, tile);
    texture.minFilter = texture.magFilter = THREE.LinearFilter;
    texture.needsUpdate = true;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(width, tile, { depthBuffer: false });
    const rgba = new Uint8Array(width * tile * 4);
    const originalRandom = Math.random;
    let state = 0x853c49e6;
    // Seed the reference's random draws, leaving unrelated resource UUIDs on the system RNG.
    Math.random = () => {
        const caller = new Error().stack.split("\n")[2];
        if (!/randFloat |randInt |GlitchPass.render /.test(caller)) return originalRandom();
        state = (Math.imul(1664525, state) + 1013904223) >>> 0;
        return (state >>> 8) / 16777216;
    };
    let pass;
    try {
        pass = new GlitchPass();
        if (pass._randX !== 220) throw new Error("Unexpected GlitchPass random draw order");
        for (let frame = 0; frame <= frames.at(-1); ++frame) {
            pass.goWild = frame >= 136;
            pass.render(renderer, target, { texture });
            if (frame === 0 && pass._randX !== 135) {
                throw new Error("Unexpected interval after the first glitch");
            }
            const row = frames.indexOf(frame) + 1;
            if (row === 0) continue;
            renderer.readRenderTargetPixels(target, 0, 0, width, tile, rgba);
            for (let y = 0; y < tile; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((tile - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * tile + y) * width + x) * 3);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) throw new Error("GlitchPass readback failed");
        return { width, height: tile * (frames.length + 1), revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        Math.random = originalRandom;
        pass?.dispose();
        target.dispose();
        texture.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render both copy and blend modes with the original TexturePass.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Four-row atlas.
 */
function CaptureTextureOverlay() {
    const width = 64;
    const tile = 24;
    const base = new THREE.DataTexture(
        new Uint8Array([64, 80, 160, 255, 32, 112, 96, 255]), 2, 1);
    // CopyShader uses premultiplied inputs. WebGL uploads the bottom row first.
    const overlay = new THREE.DataTexture(
        new Uint8Array([0, 0, 0, 0, 224, 192, 32, 255, 240, 32, 16, 255, 0, 100, 80, 128]),
        2, 2);
    base.needsUpdate = overlay.needsUpdate = true;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    const output = new THREE.WebGLRenderTarget(width, tile, { depthBuffer: false });
    const backdrop = new TexturePass(base);
    const layer = new TexturePass(overlay);
    const rgba = new Uint8Array(width * tile * 4);
    const pixels = new Uint8Array(width * tile * 4 * 3);
    try {
        for (const [row, opacities] of [[], [0.5], [1], [0.5, 0.25, 0]].entries()) {
            backdrop.render(renderer, null, output);
            for (const opacity of opacities) {
                layer.opacity = opacity;
                layer.render(renderer, null, output);
            }
            renderer.readRenderTargetPixels(output, 0, 0, width, tile, rgba);
            for (let y = 0; y < tile; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((tile - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * tile + y) * width + x) * 3);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js TexturePass fixture failed");
        }
        return { width, height: tile * 4, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        layer.dispose();
        backdrop.dispose();
        output.dispose();
        overlay.dispose();
        base.dispose();
        renderer.dispose();
    }
}

/** @brief Compare sky directions, native cube seams and alpha with the original CubeTexturePass. */
function CaptureCubeTexture() {
    const width = 120;
    const height = 80;
    const edge = 16;
    const aims = [[0, 0, -1], [1, 0.05, 0.4], [0.3, 1, 0.14], [-0.2, -1, 0.15],
        [1, 0.66, 1], [0, 0, 1], [0.15, -0.03, -1], [-1, 0.17, -0.18]];
    const faces = alpha => Array.from({ length: 6 }, (_, face) => {
        const data = new Uint8Array(edge * edge * 4);
        for (let y = 0; y < edge; ++y) {
            for (let x = 0; x < edge; ++x) {
                data.set([24 + face * 31 + x * 2, 32 + face * 7 + y * 11,
                    20 + face * 29 + (x + y) * 2, alpha], (y * edge + x) * 4);
            }
        }
        return new THREE.DataTexture(data, edge, edge);
    });
    const resources = [];
    const cube = (filter, space, alpha = 255) => {
        const layers = faces(alpha);
        const texture = new THREE.CubeTexture(layers);
        texture.generateMipmaps = false;
        texture.minFilter = texture.magFilter = filter;
        texture.colorSpace = space;
        texture.needsUpdate = true;
        resources.push(...layers, texture);
        return texture;
    };
    const linear = cube(THREE.LinearFilter, THREE.LinearSRGBColorSpace);
    const srgb = cube(THREE.LinearFilter, THREE.SRGBColorSpace);
    const nearest = cube(THREE.NearestFilter, THREE.LinearSRGBColorSpace);
    const translucent = cube(THREE.LinearFilter, THREE.LinearSRGBColorSpace, 128);
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    renderer.setClearColor(new THREE.Color().setRGB(24 / 255, 48 / 255, 80 / 255), 1);
    const camera = new THREE.PerspectiveCamera(62, width / height, 0.1, 100);
    const pass = new CubeTexturePass(camera, linear);
    const output = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * aims.length * 3);
    try {
        for (const [row, aim] of aims.entries()) {
            camera.lookAt(...aim);
            camera.zoom = row === 5 ? 1.8 : 1;
            camera.updateProjectionMatrix();
            camera.updateMatrixWorld(true);
            pass.tCube = row === 5 ? srgb : row === 6 ? nearest : row === 7 ? translucent : linear;
            pass.opacity = row === 7 ? 0.375 : 1;
            pass.clear = true;
            pass.render(renderer, null, output);
            renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    const to = ((row * height + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js CubeTexturePass fixture failed");
        }
        return { width, height: height * aims.length, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const resource of [pass, output, ...resources]) resource.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture stock scene pixelation with disabled, isolated, and combined outline controls.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Pixelation atlas.
 */
function CaptureRenderPixelated() {
    const width = 126;
    const height = 84;
    const settings = [[6, 0, 0], [6, 0, 0.4], [6, 0.3, 0], [7, 0.3, 0.4]];
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    renderer.setClearColor(new THREE.Color().setRGB(22 / 255, 30 / 255, 38 / 255), 1);
    const scene = new THREE.Scene();
    const camera = new THREE.OrthographicCamera(-3, 3, 2, -2, 0.1, 20);
    camera.position.set(0, 0, 6);
    camera.lookAt(0, 0, 0);
    const add = (size, position, euler, color) => {
        const mesh = new THREE.Mesh(new THREE.BoxGeometry(...size),
            new THREE.MeshBasicMaterial({ color: new THREE.Color().setRGB(...color) }));
        mesh.position.set(...position);
        mesh.rotation.set(...euler);
        scene.add(mesh);
    };
    add([3.8, 2.55, 0.28], [0.2, -0.19, -0.75], [0, 0, 0], [0.25, 0.33, 0.42]);
    add([1.48, 1.31, 1.12], [-1.05, 0.26, 0.7], [0, -0.55, 0], [0.65, 0.32, 0.15]);
    add([1.42, 1.33, 1.14], [0.95, -0.17, 0.95], [0.48, 0, 0], [0.18, 0.56, 0.34]);

    const pass = new RenderPixelatedPass(6, scene, camera);
    const output = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * settings.length * 3);
    try {
        pass.setSize(width, height);
        for (const [row, [pixelSize, normal, depth]] of settings.entries()) {
            pass.setPixelSize(pixelSize);
            pass.normalEdgeStrength = normal;
            pass.depthEdgeStrength = depth;
            pass.render(renderer, output);
            renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    const to = ((row * height + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js RenderPixelatedPass fixture failed");
        }
        return {
            width, height: height * settings.length, revision: THREE.REVISION,
            pixels: Array.from(pixels),
        };
    } finally {
        for (const mesh of scene.children) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        pass.dispose();
        output.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Run the original OutlinePass with group selection, hidden edges, glow and pattern.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Outline atlas.
 */
function CaptureOutline() {
    const width = 132;
    const height = 88;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    const scene = new THREE.Scene();
    scene.background = new THREE.Color().setRGB(0.07, 0.07, 0.07);
    const camera = new THREE.OrthographicCamera(-3, 3, 2, -2, 0.1, 20);
    camera.position.set(0, 0, 6);
    camera.lookAt(0, 0, 0);
    const resources = [];
    const add = (parent, size, position, gray) => {
        const geometry = new THREE.BoxGeometry(...size);
        const material = new THREE.MeshBasicMaterial({ color: new THREE.Color().setRGB(gray, gray, gray) });
        const mesh = new THREE.Mesh(geometry, material);
        mesh.position.set(...position);
        parent.add(mesh);
        resources.push(geometry, material);
    };
    const selection = new THREE.Group();
    add(selection, [2.6, 1.7, 0.60], [-0.60, 0.21, 0.40], 0.25);
    add(selection, [0.68, 0.69, 0.42], [1.65, 0.65, 0.65], 0.42);
    scene.add(selection);
    add(scene, [1.21, 2.77, 0.55], [0.19, 0.11, 1.65], 0.17);

    const pattern = new THREE.DataTexture(new Uint8Array([
        225, 225, 225, 255, 48, 48, 48, 255,
        48, 48, 48, 255, 225, 225, 225, 255,
    ]), 2, 2);
    pattern.wrapS = pattern.wrapT = THREE.RepeatWrapping;
    pattern.needsUpdate = true;
    const pass = new OutlinePass(new THREE.Vector2(width, height), scene, camera, [selection]);
    pass.visibleEdgeColor.setRGB(0.12, 0.80, 0.35);
    pass.hiddenEdgeColor.setRGB(0.85, 0.18, 0.10);
    const beauty = new THREE.WebGLRenderTarget(width, height, { type: THREE.HalfFloatType });
    const output = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const material = new THREE.ShaderMaterial({
        uniforms: THREE.UniformsUtils.clone(CopyShader.uniforms),
        vertexShader: CopyShader.vertexShader, fragmentShader: CopyShader.fragmentShader,
        depthWrite: false, depthTest: false, blending: THREE.NoBlending,
    });
    const copy = new FullScreenQuad(material);
    resources.push(pattern, pass, beauty, output, material, copy);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * 3);
    try {
        for (let row = 0; row < 3; ++row) {
            pass.edgeThickness = row === 0 ? 1 : 2.25;
            pass.edgeGlow = row === 0 ? 0 : 0.60;
            pass.downSampleRatio = row === 0 ? 2 : 3;
            pass.edgeStrength = row < 2 ? 3 : 0;
            pass.usePatternTexture = row === 2;
            pass.patternTexture = row === 2 ? pattern : null;
            pass.setSize(width, height);

            renderer.setRenderTarget(beauty);
            renderer.render(scene, camera);
            pass.render(renderer, null, beauty);
            renderer.setRenderTarget(output);
            material.uniforms.tDiffuse.value = beauty.texture;
            copy.render(renderer);
            renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    const to = ((row * height + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js OutlinePass fixture failed");
        }
        return { width, height: height * 3, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const resource of resources) resource.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render every stock halftone shape and blend using an identical byte-color image.
 * @param {boolean} flat Use constant color so GPU sine precision cannot change the sampled tone.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Print atlas.
 */
function CaptureHalftone(flat) {
    const width = 192;
    const height = 64;
    const source = new Uint8Array(width * height * 4);
    // The upload starts at the bottom of the screen, unlike the native Canvas2D fixture.
    for (let y = 0; y < height; ++y) {
        const band = Math.floor((height - y - 1) / 16);
        for (let x = 0; x < width; ++x) {
            const column = Math.floor(x / 16);
            const ink = flat ? [96, 160, 200, 255] : [(column * 19 + band * 41 + 24) % 256,
                (column * 47 + band * 17 + 63) % 256,
                (column * 29 + band * 57 + 36) % 256, 255];
            source.set(ink, (y * width + x) * 4);
        }
    }
    const variants = [
        { disable: true },
        {},
        { shape: 2, radius: 7.25, scatter: flat ? 0 : 0.55, blending: 0.65, blendingMode: 2 },
        { shape: 3, radius: 2.25, rotateR: 0, rotateG: 0, rotateB: 0,
            blending: 0.75, blendingMode: 3 },
        { shape: 4, radius: 5.5, blending: 0.5, blendingMode: 4, greyscale: true },
        { shape: 5, radius: 10, rotateR: -0.67, rotateG: 0.2, rotateB: -0.11,
            blending: 0.85, blendingMode: 5 },
        { greyscale: true, disable: true },
        { blending: 0, greyscale: true },
    ];
    const data = new THREE.DataTexture(source, width, height);
    data.minFilter = data.magFilter = THREE.LinearFilter;
    data.needsUpdate = true;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const output = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const rgba = new Uint8Array(source.length);
    const pixels = new Uint8Array(width * height * variants.length * 3);
    try {
        for (const [row, options] of variants.entries()) {
            const pass = new HalftonePass(options);
            try {
                pass.setSize(width, height);
                pass.render(renderer, output, { texture: data });
                renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
                for (let y = 0; y < height; ++y) {
                    for (let x = 0; x < width; ++x) {
                        const from = ((height - y - 1) * width + x) * 4;
                        const to = ((row * height + y) * width + x) * 3;
                        pixels.set(rgba.subarray(from, from + 3), to);
                    }
                }
            } finally {
                pass.dispose();
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js HalftonePass fixture failed");
        }
        return { width, height: height * variants.length, revision: THREE.REVISION,
            pixels: Array.from(pixels) };
    } finally {
        output.dispose();
        data.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Use Three.js LOD traversal, camera zoom, and layers on the native parity scene.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Nine scene poses.
 */
function CaptureLodLayers() {
    const width = 128;
    const height = 96;
    const color = (r, g, b) =>
        new THREE.Color().setRGB(r / 255, g / 255, b / 255, THREE.LinearSRGBColorSpace);
    const resources = [];
    const mesh = (w, h, r, g, b) => {
        const geometry = new THREE.BoxGeometry(w, h, 0.125);
        const material = new THREE.MeshBasicMaterial({ color: color(r, g, b) });
        resources.push(geometry, material);
        return new THREE.Mesh(geometry, material);
    };
    const poses = [
        [0, 4.0, 1], [0, 5.2, 1], [0, 4.5, 1], [1, 4.5, 1], [1, 9.5, 1],
        [1, 9.5, 2], [0, 3.8, 1], [0, 7.0, 1], [0, 7.0, 1],
    ];
    // Three.js mutates the scene node's visibility. Two equivalent scene graphs model the
    // independent camera histories that NXR keeps when both Views share one scene.
    const alternatives = [0, 1].map(index => {
        const scene = new THREE.Scene();
        scene.background = color(13, 17, 29);
        const parent = new THREE.Group();
        parent.position.set(0.5, 0, 2);
        parent.layers.set(7);
        scene.add(parent);
        const lod = new THREE.LOD();
        parent.add(lod);
        lod.addLevel(mesh(1.27, 0.58, 219, 154, 58), 9, 0.1);
        lod.addLevel(mesh(0.78, 0.69, 215, 49, 32), 0);
        lod.addLevel(mesh(1.02, 0.74, 45, 116, 222), -5, 0.2);
        const marker = mesh(0.19, 0.2, 51, 203, 120);
        marker.position.set(0.8, 0.53, 0);
        marker.layers.set(31);
        lod.add(marker);
        const camera = new THREE.OrthographicCamera(-1.25, 1.25, 0.9375, -0.9375, 0.1, 1000);
        if (index === 0) {
            camera.layers.enable(31);
        }
        return { scene, lod, camera };
    });
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const output = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * poses.length * 3);
    const draw = ({ scene, camera }, distance, zoom) => {
        camera.position.set(0.5, 0, 2 + distance);
        camera.lookAt(0.5, 0, 2);
        camera.zoom = zoom;
        camera.updateProjectionMatrix();
        renderer.setRenderTarget(output);
        renderer.render(scene, camera);
    };
    try {
        draw(alternatives[1], 3.8, 1);
        for (const [row, [cameraIndex, distance, zoom]] of poses.entries()) {
            const entry = alternatives[cameraIndex];
            if (row === 1) {
                draw(entry, 3.8, 1);
            } else if (row === 7) {
                draw(entry, 10, 1);
                entry.lod.autoUpdate = false;
            } else if (row === 8) {
                entry.camera.layers.set(31);
            }
            draw(entry, distance, zoom);
            renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    const to = ((row * height + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js LOD and layers fixture failed");
        }
        return { width, height: height * poses.length, revision: THREE.REVISION,
            pixels: Array.from(pixels) };
    } finally {
        for (const resource of resources) resource.dispose();
        output.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture the stock Three.js PointsMaterial at fixed and attenuated sizes.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Point atlas.
 */
function CapturePoints() {
    const width = 128;
    const height = 128;
    const resources = [];
    const makeScene = () => {
        const scene = new THREE.Scene();
        scene.background = new THREE.Color().setRGB(12 / 255, 20 / 255, 28 / 255,
            THREE.LinearSRGBColorSpace);
        return scene;
    };
    const makePoints = (positions, colors, parameters) => {
        const geometry = new THREE.BufferGeometry();
        geometry.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
        if (colors) {
            geometry.setAttribute("color", new THREE.Float32BufferAttribute(colors, 4));
        }
        const material = new THREE.PointsMaterial(parameters);
        resources.push(geometry, material);
        return new THREE.Points(geometry, material);
    };
    const dataTexture = pixels => {
        // DataTexture rows begin at the bottom, while the native Texture stores top-down bytes.
        const texture = new THREE.DataTexture(
            new Uint8Array([...pixels.slice(8), ...pixels.slice(0, 8)]), 2, 2);
        texture.minFilter = texture.magFilter = THREE.NearestFilter;
        texture.needsUpdate = true;
        resources.push(texture);
        return texture;
    };
    const ortho = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.1, 1000);
    const perspective = new THREE.PerspectiveCamera(90, 1, 0.1, 1000);
    ortho.position.z = perspective.position.z = 4;
    const flat = makeScene();
    flat.add(makePoints([-0.625, 0.5, 0, 0, 0.5, 0, 0.625, 0.5, 0],
        [0, 0.5, 1, 1, 1, 0, 0, 1, 0, 1, 0, 1], { size: 12, vertexColors: true }));
    const cube = new THREE.BoxGeometry(0.25, 0.25, 0.125);
    const cubeMaterial = new THREE.MeshBasicMaterial({ color: 0x0000ff });
    const occluder = new THREE.Mesh(cube, cubeMaterial);
    resources.push(cube, cubeMaterial);
    occluder.position.set(-0.625, 0.5, 1);
    flat.add(occluder);
    const mapped = makeScene();
    mapped.add(makePoints([0, 0, 0], null, {
        size: 40, opacity: 0.5, transparent: true, depthWrite: false, alphaTest: 0.1,
        map: dataTexture([240, 64, 32, 255, 48, 224, 96, 255, 64, 112, 240, 255, 224, 192, 48, 255]),
        alphaMap: dataTexture([255, 255, 255, 255, 255, 0, 255, 255,
            255, 64, 255, 255, 255, 255, 255, 255]),
    }));
    const attenuated = makeScene();
    attenuated.add(makePoints([-2, 0, 0, 4, 0, -4, 4.15, 0.7, 0, 0, 0, 3.95],
        [0.75, 0.3, 0, 1, 0.25, 0.75, 1, 1, 1, 1, 0, 1, 1, 0, 1, 1],
        { size: 2, vertexColors: true }));
    const unit = makeScene();
    unit.add(makePoints([-0.4921875, 0.4921875, 0, 0.0078125, -0.0078125, 0],
        [1, 0, 0, 1, 0, 1, 1, 1], { sizeAttenuation: false, vertexColors: true }));
    const poses = [[flat, ortho, 1], [flat, ortho, 2], [mapped, ortho, 1],
        [attenuated, perspective, 1], [unit, ortho, 1]];
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const output = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * poses.length);
    try {
        for (const [row, [scene, camera, ratio]] of poses.entries()) {
            renderer.setPixelRatio(ratio);
            renderer.setSize(width / ratio, height / ratio, false);
            renderer.setRenderTarget(output);
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    const to = ((row * height + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js points fixture failed");
        }
        return { width, height: height * poses.length, revision: THREE.REVISION,
            pixels: Array.from(pixels) };
    } finally {
        for (const resource of resources) resource.dispose();
        output.dispose();
        renderer.dispose();
    }
}

/** @brief Add the same fractional-pixel opaque and translucent triangles as the native test. */
function AddCoverageTriangles(scene) {
    return msaaTriangles.map(({ points, z, color, opacity }) => {
        const geometry = new THREE.BufferGeometry();
        geometry.setAttribute("position", new THREE.Float32BufferAttribute(
            points.flatMap(([x, y]) => [2 * x / msaaWidth - 1, 1 - 2 * y / msaaHeight, z]), 3));
        const material = new THREE.MeshBasicMaterial({
            color: new THREE.Color().setRGB(...color), opacity,
            transparent: opacity < 1, depthWrite: opacity === 1,
        });
        const mesh = new THREE.Mesh(geometry, material);
        scene.add(mesh);
        return mesh;
    });
}

/** @brief Capture stock WebGLRenderTarget with zero and four raster samples. */
function CaptureSceneMsaa() {
    const width = msaaWidth;
    const height = msaaHeight;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    renderer.setClearColor(0, 0);
    renderer.toneMapping = THREE.NoToneMapping;
    const scene = new THREE.Scene();
    const camera = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.1, 10);
    camera.position.z = 3;
    const meshes = AddCoverageTriangles(scene);
    const targets = [0, 4].map(samples => new THREE.WebGLRenderTarget(width, height, { samples }));
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 6);
    try {
        for (const [row, target] of targets.entries()) {
            renderer.setRenderTarget(target);
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    const to = ((row * height + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                }
            }
            if (renderer.getContext().getError() !== 0) {
                throw new Error(`Reading the Three.js ${target.samples}-sample target failed`);
            }
            if (target.samples && !rgba.some((value, index) =>
                index % 4 === 3 && value > 1 && value < 254 && Math.abs(value - 128) > 1)) {
                throw new Error("The reference did not resolve fractional multisample coverage");
            }
        }
        return { width, height: height * 2, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const target of targets) target.dispose();
        for (const mesh of meshes) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        renderer.dispose();
    }
}

/** @brief Time a million-point stream with the same dense or sparse layout as Nerion. */
export function BenchmarkDrawRange({ sparse = false, capture = false } = {}) {
    const width = 768, height = 512, count = 1_000_000, selected = 1024, samples = 16;
    const first = sparse ? 488 * selected : count - selected;
    const positions = new Float32Array(3 * count);
    const colors = new Float32Array(3 * count);
    for (let i = 0; i < count; ++i) {
        const chosen = i >= first && i < first + selected;
        const offset = sparse ? 8.25 : 8.5;
        positions[3 * i] = i % 752 + offset + (sparse && !chosen ? 1536 : 0);
        positions[3 * i + 1] = (53 * i) % 496 + offset;
        colors[3 * i + Number(chosen)] = 1;
    }
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute("position", new THREE.BufferAttribute(positions, 3));
    geometry.setAttribute("color", new THREE.BufferAttribute(colors, 3));
    const material = new THREE.PointsMaterial({ size: 4, sizeAttenuation: false, vertexColors: true });
    const scene = new THREE.Scene();
    scene.add(new THREE.Points(geometry, material));
    const camera = new THREE.OrthographicCamera(0, width, height, 0, 0.1, 15);
    camera.position.z = 4;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const pixels = new Uint8Array(width * height * 4);
    const draw = (start, size) => {
        geometry.setDrawRange(start, size);
        renderer.setRenderTarget(target);
        renderer.render(scene, camera);
        renderer.readRenderTargetPixels(target, 0, 0, width, height, pixels);
        if (renderer.info.render.points !== size) throw new Error("WebGL range submitted the wrong number of points");
    };
    try {
        draw(0, count);
        const full = sparse ? pixels.slice() : null;
        draw(first, selected);
        if (full && !full.every((byte, index) => byte === pixels[index])) {
            throw new Error("The sparse Three.js reference changed when submitting just the visible page");
        }
        const elapsed = [[], []];
        for (let i = 0; i < samples; ++i) {
            let start = performance.now();
            draw(0, count);
            elapsed[0].push(performance.now() - start);
            start = performance.now();
            draw(first, selected);
            elapsed[1].push(performance.now() - start);
        }
        const p50 = elapsed.map(times => times.sort((a, b) => a - b)[Math.floor(times.length / 2)]);
        let frame;
        if (capture) {
            const rgb = new Uint8Array(width * height * 3);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const offset = ((height - y - 1) * width + x) * 4;
                    rgb.set(pixels.subarray(offset, offset + 3), (y * width + x) * 3);
                }
            }
            frame = { width, height, revision: THREE.REVISION, pixels: Array.from(rgb) };
        }
        return { width, height, revision: THREE.REVISION, count, selected, p50, frame };
    } finally {
        geometry.dispose();
        material.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Time the same sparse animated triangle scene as the native morph benchmark. */
export function BenchmarkMorphCulling() {
    const width = 384, height = 256, count = 12000, first = 6500, visible = 24, samples = 16;
    const geometry = new THREE.PlaneGeometry(0.75, 0.75, 16, 16);
    const deltas = new Float32Array(3 * geometry.attributes.position.count);
    for (let index = 0; index < deltas.length; index += 3) deltas[index] = 0.25;
    geometry.morphAttributes.position = [new THREE.BufferAttribute(deltas, 3)];
    geometry.morphTargetsRelative = true;
    const material = new THREE.MeshBasicMaterial({ color: new THREE.Color(0.25, 0.75, 1) });
    const pose = new THREE.Mesh(geometry, material);
    pose.morphTargetInfluences[0] = 1;
    const full = new THREE.InstancedMesh(geometry, material, count);
    const sparse = new THREE.InstancedMesh(geometry, material, visible);
    const matrix = new THREE.Matrix4();
    for (let slot = 0; slot < count; ++slot) {
        const chosen = slot >= first && slot < first + visible;
        const cell = chosen ? slot - first : slot;
        matrix.makeTranslation(1.5 * (cell % 6) - 4 + (chosen ? 0 : 16),
            1.5 * (Math.floor(cell / 6) % 4) - 2.25, 0);
        full.setMatrixAt(slot, matrix);
        full.setMorphAt(slot, pose);
        // The smaller mesh measures the cost when the application preselects the same slots.
        if (chosen) {
            sparse.setMatrixAt(cell, matrix);
            sparse.setMorphAt(cell, pose);
        }
    }
    full.morphTexture.needsUpdate = sparse.morphTexture.needsUpdate = true;
    const scene = new THREE.Scene();
    scene.add(full, sparse);
    const camera = new THREE.OrthographicCamera(-6, 6, 4, -4, 0.1, 20);
    camera.position.z = 4;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    renderer.setClearColor(new THREE.Color(0.0625, 0.125, 0.25));
    const target = new THREE.WebGLRenderTarget(width, height);
    renderer.setRenderTarget(target);
    const pixels = new Uint8Array(width * height * 4);
    const draw = selectedOnly => {
        full.visible = !selectedOnly;
        sparse.visible = selectedOnly;
        renderer.render(scene, camera);
        renderer.readRenderTargetPixels(target, 0, 0, width, height, pixels);
        if (renderer.info.render.triangles !== (selectedOnly ? visible : count) * 512) {
            throw new Error("Three.js submitted an unexpected number of animated triangles");
        }
    };
    try {
        draw(false);
        const baseline = pixels.slice();
        // Confirm that both configurations submitted nondegenerate morphed panels.
        const bluePixels = baseline.filter((byte, index) => index % 4 === 2 && byte === 255).length;
        if (bluePixels !== visible * 24 * 24) {
            throw new Error("Three.js failed to cover the expected animated panel area");
        }
        draw(true);
        if (!baseline.every((byte, index) => byte === pixels[index])) {
            throw new Error("Preselecting the visible Three.js instances changed the capture");
        }
        const elapsed = [[], []];
        for (let sample = 0; sample < samples; ++sample) {
            for (let order = 0; order < elapsed.length; ++order) {
                const mode = (sample + order) % elapsed.length;
                const start = performance.now();
                draw(mode === 1);
                elapsed[mode].push(performance.now() - start);
            }
        }
        const rgb = new Uint8Array(width * height * 3);
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const offset = ((height - y - 1) * width + x) * 4;
                rgb.set(pixels.subarray(offset, offset + 3), (y * width + x) * 3);
            }
        }
        const p50 = elapsed.map(times => times.sort((a, b) => a - b)[Math.floor(samples / 2)]);
        return { width, height, count, visible, p50, revision: THREE.REVISION, pixels: Array.from(rgb) };
    } finally {
        full.dispose();
        sparse.dispose();
        geometry.dispose();
        material.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Time the native reference grid with every animated placement visible. */
export async function BenchmarkDenseMorphs(profile = false) {
    const width = 384, height = 256, count = 12000, columns = 120, warm = 4, samples = 16;
    const geometry = new THREE.PlaneGeometry(0.75, 0.75, 16, 16);
    const deltas = new Float32Array(3 * geometry.attributes.position.count);
    for (let index = 0; index < deltas.length; index += 3) deltas[index] = 0.25;
    geometry.morphAttributes.position = [new THREE.BufferAttribute(deltas, 3)];
    geometry.morphTargetsRelative = true;
    const material = new THREE.MeshNormalMaterial();
    const pose = new THREE.Mesh(geometry, material);
    pose.morphTargetInfluences[0] = 1;
    const mesh = new THREE.InstancedMesh(geometry, material, count);
    const matrix = new THREE.Matrix4().makeScale(0.0625, 0.0625, 1);
    for (let slot = 0; slot < count; ++slot) {
        matrix.setPosition((10 + 3 * (slot % columns)) / 32 - 6,
            (28.5 + 2 * Math.floor(slot / columns)) / 32 - 4, 0);
        mesh.setMatrixAt(slot, matrix);
        mesh.setMorphAt(slot, pose);
    }
    mesh.morphTexture.needsUpdate = true;
    const scene = new THREE.Scene();
    scene.add(mesh);
    const camera = new THREE.OrthographicCamera(-6, 6, 4, -4, 0.1, 20);
    camera.position.z = 4;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    renderer.setClearColor(new THREE.Color(0.0625, 0.125, 0.25));
    const target = new THREE.WebGLRenderTarget(width, height);
    renderer.setRenderTarget(target);
    const gl = renderer.getContext();
    const timer = profile ? gl.getExtension("EXT_disjoint_timer_query_webgl2") : null;
    const queries = [];
    const pixels = new Uint8Array(width * height * 4);
    const read = () => {
        renderer.readRenderTargetPixels(target, 0, 0, width, height, pixels);
        if (renderer.info.render.triangles !== count * 512) {
            throw new Error("Three.js did not submit the full dense Morph grid");
        }
    };
    const median = times => times.sort((a, b) => a - b)[Math.floor(times.length / 2)];
    try {
        for (let index = 0; index < warm; ++index) {
            renderer.render(scene, camera);
            read();
        }
        const elapsed = [];
        const submitted = [], completed = [];
        for (let index = 0; index < samples; ++index) {
            const query = timer ? gl.createQuery() : null;
            if (query) {
                queries.push(query);
                gl.beginQuery(timer.TIME_ELAPSED_EXT, query);
            }
            const start = performance.now();
            renderer.render(scene, camera);
            if (query) gl.endQuery(timer.TIME_ELAPSED_EXT);
            const beforeRead = profile ? performance.now() : 0;
            read();
            const end = performance.now();
            if (profile) {
                submitted.push(beforeRead - start);
                completed.push(end - beforeRead);
            }
            elapsed.push(end - start);
        }
        // WebGL can publish completed queries only after yielding back to the browser.
        const gpuTimes = [];
        if (queries.length) {
            for (let attempt = 0; attempt < 30; ++attempt) {
                await new Promise(resolve => setTimeout(resolve, 0));
                if (queries.every(query => gl.getQueryParameter(query, gl.QUERY_RESULT_AVAILABLE))) {
                    break;
                }
            }
            if (!gl.getParameter(timer.GPU_DISJOINT_EXT)) {
                for (const query of queries) {
                    if (gl.getQueryParameter(query, gl.QUERY_RESULT_AVAILABLE)) {
                        const ns = gl.getQueryParameter(query, gl.QUERY_RESULT);
                        if (ns > 0) gpuTimes.push(ns / 1e6);
                    }
                }
            }
        }
        const rgb = new Uint8Array(width * height * 3);
        let panels = 0;
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const offset = ((height - y - 1) * width + x) * 4;
                rgb.set(pixels.subarray(offset, offset + 3), (y * width + x) * 3);
                if (pixels[offset + 2] === 255) ++panels;
            }
        }
        if (panels !== count) throw new Error("Three.js missed dense Morph grid coverage");
        let completion;
        if (profile) {
            // Move the camera by the same subpixel steps as the full native submission.
            const { ProfileCompletedFrames } = await import("/frame-completion.mjs");
            completion = await ProfileCompletedFrames(gl, index => {
                camera.position.x = (index % 16 - 8) / 1024;
                renderer.render(scene, camera);
                if (renderer.info.render.triangles !== count * 512) {
                    throw new Error("The moving camera did not draw the full dense grid");
                }
            }, 7, 100);
        }
        return { width, height, count, p50: median(elapsed), calls: renderer.info.render.calls,
            submit: profile ? median(submitted) : null, complete: profile ? median(completed) : null,
            gpu: gpuTimes.length ? median(gpuTimes) : null, gpuSamples: gpuTimes.length,
            revision: THREE.REVISION, pixels: Array.from(rgb), ...completion };
    } finally {
        for (const query of queries) gl.deleteQuery(query);
        mesh.dispose();
        geometry.dispose();
        material.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Capture the same indexed and sequential draw ranges as Nerion. */
function CaptureDrawRange() {
    const width = 96, height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const camera = new THREE.OrthographicCamera(-3, 3, 2, -2, 0.1, 15);
    camera.position.z = 4;
    const plane = new THREE.PlaneGeometry(1, 1);
    const source = plane.getAttribute("position");
    const vertices = [];
    const indices = [];
    for (const x of [-2, 0, 2]) {
        const base = vertices.length / 3;
        for (let i = 0; i < source.count; ++i) {
            vertices.push(source.getX(i) + x, source.getY(i), source.getZ(i));
        }
        for (const index of plane.index.array) indices.push(base + index);
    }
    const indexed = new THREE.BufferGeometry();
    indexed.setAttribute("position", new THREE.Float32BufferAttribute(vertices, 3));
    indexed.setIndex(indices);
    const sequential = indexed.toNonIndexed();
    const material = new THREE.MeshBasicMaterial({ color: 0xff0000 });
    const mesh = new THREE.Mesh(indexed, material);
    const scene = new THREE.Scene();
    scene.add(mesh);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * 4);
    const cases = [[indexed, 6, 6], [sequential, 12, Infinity],
        [sequential, 0xffffffff, Infinity], [indexed, 0, Infinity]];
    try {
        for (const [row, [geometry, first, count]] of cases.entries()) {
            mesh.geometry = geometry;
            geometry.setDrawRange(first, count);
            renderer.setRenderTarget(target);
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const src = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(src, src + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        return { width, height: height * cases.length, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        plane.dispose();
        indexed.dispose();
        sequential.dispose();
        material.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Capture the same single-sample hashed depth and coverage cases as Nerion. */
function CaptureAlphaHash() {
    const width = 96, height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    const target = new THREE.WebGLRenderTarget(width, height);
    const camera = new THREE.OrthographicCamera(-1.5, 1.5, 1, -1, 0.1, 12);
    // Use the same subcell offset as the native fixture.
    camera.position.set(0.00035, 0.00061, 4);
    const geometry = new THREE.PlaneGeometry(4, 3);
    const scene = new THREE.Scene();
    const map = new THREE.DataTexture(new Uint8Array([255, 255, 255, 128]), 1, 1);
    map.needsUpdate = true;
    const materials = [
        new THREE.MeshBasicMaterial({ color: 0xff0000, alphaHash: true, opacity: 0.35 }),
        new THREE.MeshStandardMaterial({ color: 0, emissive: 0xff0000, alphaHash: true, opacity: 0.65 }),
        new THREE.MeshBasicMaterial({ color: 0xff0000, alphaHash: true, map }),
        new THREE.MeshBasicMaterial({ color: 0xff0000, alphaHash: true }),
        new THREE.MeshBasicMaterial({ color: 0xff0000, alphaHash: true, opacity: 0 }),
        new THREE.MeshBasicMaterial({ color: 0xff0000, alphaHash: true, opacity: 0.35, alphaTest: 0.4 }),
    ];
    const foreground = new THREE.Mesh(geometry, materials[0]);
    foreground.position.z = 0.4;
    const background = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ color: 0x0000ff }));
    background.position.z = -0.4;
    background.renderOrder = 1;
    scene.add(foreground, background);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * materials.length);
    try {
        for (const [row, material] of materials.entries()) {
            renderer.setRenderTarget(target);
            foreground.material = material;
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        return { width, height: height * materials.length, pixels: Array.from(pixels), revision: THREE.REVISION };
    } finally {
        for (const material of materials) material.dispose();
        background.material.dispose();
        geometry.dispose();
        map.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Capture stock MeshBasicMaterial with independent color, alpha, baked light and AO maps. */
function CaptureBasicMaps() {
    const width = 96, height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const camera = new THREE.OrthographicCamera(-1.5, 1.5, 1, -1, 0.1, 12);
    camera.position.z = 4;
    const geometry = new THREE.PlaneGeometry(4, 3);
    const baseUv = geometry.getAttribute("uv");
    const first = [], second = [];
    for (let index = 0; index < baseUv.count; ++index) {
        const u = baseUv.getX(index), v = 1 - baseUv.getY(index);
        first.push(1 - u, v);
        second.push(v, u);
    }
    geometry.setAttribute("uv1", new THREE.Float32BufferAttribute(first, 2));
    geometry.setAttribute("uv2", new THREE.Float32BufferAttribute(second, 2));
    const texture = (bytes, colorSpace, channel = 0, offset = 0) => {
        const value = new THREE.DataTexture(new Uint8Array(bytes), 2, 1);
        value.colorSpace = colorSpace;
        value.channel = channel;
        value.offset.x = offset;
        value.needsUpdate = true;
        return value;
    };
    const map = texture([255, 255, 255, 204, 255, 255, 255, 255], THREE.NoColorSpace);
    const lightMap = texture([64, 141, 230, 255, 210, 60, 95, 255], THREE.SRGBColorSpace, 1, 0.07);
    const aoMap = texture([42, 252, 19, 255, 200, 30, 245, 255], THREE.NoColorSpace, 2, 0.08);
    const alphaMap = texture([255, 40, 207, 0, 10, 210, 243, 0], THREE.NoColorSpace, 0, 0.04);
    const baked = { map, lightMap, lightMapIntensity: 2.2 };
    const modulated = { ...baked, aoMap, aoMapIntensity: 0.75 };
    const materials = [
        { map }, baked, modulated, { map, aoMap, aoMapIntensity: 0.75 },
        { ...modulated, lightMapIntensity: 0 }, { ...modulated, alphaMap, alphaTest: 0.5 },
        { ...modulated, alphaMap, transparent: true, opacity: 0.65 },
    ].map(options => new THREE.MeshBasicMaterial(options));
    const scene = new THREE.Scene();
    const backdrop = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ color: 0x0000ff }));
    const foreground = new THREE.Mesh(geometry, materials[0]);
    foreground.position.z = 0.5;
    const light = new THREE.DirectionalLight(new THREE.Color().setRGB(1, 0.23, 0.6), 20);
    light.position.z = 3;
    scene.add(backdrop, foreground, light);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * materials.length);
    try {
        renderer.setRenderTarget(target);
        for (const [row, material] of materials.entries()) {
            foreground.material = material;
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        return { width, height: height * materials.length, pixels: Array.from(pixels), revision: THREE.REVISION };
    } finally {
        for (const material of materials) material.dispose();
        for (const source of [map, lightMap, aoMap, alphaMap]) source.dispose();
        backdrop.material.dispose();
        geometry.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Capture Three.js scene material overrides and their original queue order. */
function CaptureSceneMaterialOverride() {
    const width = 96, height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const camera = new THREE.OrthographicCamera(0, 96, 64, 0, 0.1, 12);
    camera.position.z = 4;
    const scene = new THREE.Scene();
    const add = (material, x, z, w, order, y = 32, h = 32) => {
        const mesh = new THREE.Mesh(new THREE.PlaneGeometry(w, h), material);
        mesh.position.set(x, y, z);
        mesh.renderOrder = order;
        scene.add(mesh);
        return mesh;
    };
    const basic = options => new THREE.MeshBasicMaterial(options);
    const opaqueBlue = basic({ color: 0x0000ff });
    opaqueBlue.allowOverride = false;
    add(opaqueBlue, 48, -1, 100, -8, 32, 68);
    add(basic({ color: 0xffff00 }), 30, 0.4, 40, -3);
    const opaqueGreen = basic({ color: 0x00ff00 });
    opaqueGreen.allowOverride = false;
    add(opaqueGreen, 45, 0, 46, 2);
    add(basic({ color: 0x00ffff, transparent: true, opacity: 0.5, depthWrite: false }),
        62, 0.6, 34, -4);
    const glass = add(new THREE.MeshPhysicalMaterial({ transmission: 1 }), 48, 0.4, 10, -3, 55, 8);
    add(basic({ color: 0xffffff }), 8, 0.6, 8, 0, 55, 8).layers.set(3);
    const instances = new THREE.InstancedMesh(new THREE.PlaneGeometry(8, 8),
        basic({ color: 0x00ffff }), 2);
    instances.setMatrixAt(0, new THREE.Matrix4().makeTranslation(16, 56, 0));
    instances.setMatrixAt(1, new THREE.Matrix4().makeTranslation(80, 56, 0));
    instances.setColorAt(0, new THREE.Color().setRGB(0.5, 1, 1));
    instances.setColorAt(1, new THREE.Color(0xffffff));
    scene.add(instances);
    const replacements = [
        basic({ color: 0xff0000, transparent: true, opacity: 0.5, depthWrite: false }),
        new THREE.MeshNormalMaterial(),
        null,
    ];
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * replacements.length);
    try {
        renderer.setRenderTarget(target);
        for (const [row, material] of replacements.entries()) {
            scene.overrideMaterial = material;
            glass.visible = material !== null;
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        return { width, height: height * replacements.length, pixels: Array.from(pixels), revision: THREE.REVISION };
    } finally {
        for (const material of replacements) material?.dispose();
        scene.traverse(object => {
            object.geometry?.dispose();
            object.material?.dispose();
        });
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Render an indexed Three.js material array through groups, drawRange and a morph. */
function CaptureMaterialGroups() {
    const width = 96, height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const camera = new THREE.OrthographicCamera(0, 96, 64, 0, 0.1, 12);
    camera.position.z = 4;
    const geometry = new THREE.BufferGeometry();
    const positions = [], indices = [], deltas = [];
    const addQuad = (left, right, low, high, z) => {
        const first = positions.length / 3;
        positions.push(left, low, z, right, low, z, right, high, z, left, high, z);
        for (const local of [0, 1, 2, 0, 2, 3]) indices.push(first + local);
        for (let vertex = 0; vertex < 4; ++vertex) deltas.push(0, 4, 0);
    };
    addQuad(6, 26, 22, 42, 0.5);
    addQuad(26, 46, 22, 42, 0.6);
    addQuad(38, 62, 22, 42, 0.3);
    addQuad(62, 76, 22, 42, 0.5);
    addQuad(76, 90, 22, 42, 0.5);
    addQuad(6, 90, 4, 15, 0.5);
    geometry.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
    geometry.setIndex(indices);
    geometry.morphTargetsRelative = true;
    geometry.morphAttributes.position = [new THREE.Float32BufferAttribute(deltas, 3)];
    for (const [start, count, material] of [
        [6, 6, 1], [0, 6, 0], [12, 6, 2], [18, 6, 3], [24, 6, 7], [0xfffffffe, Infinity, 0],
    ]) {
        geometry.addGroup(start, count, material);
    }
    const basic = options => new THREE.MeshBasicMaterial(options);
    const materials = [
        basic({ color: 0xff0000 }),
        basic({ color: 0x00ff00, transparent: true, opacity: 0.5, depthWrite: false }),
        basic({ color: 0xffff00 }),
        basic({ visible: false }),
    ];
    materials[2].allowOverride = false;
    const mesh = new THREE.Mesh(geometry, materials);
    const background = new THREE.Mesh(new THREE.PlaneGeometry(100, 68), basic({ color: 0x0000ff }));
    background.material.allowOverride = false;
    background.position.set(48, 32, -1);
    const scene = new THREE.Scene();
    scene.add(background, mesh);
    const override = basic({ color: 0xff00ff });
    const scalar = basic();
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * 4);
    try {
        renderer.setRenderTarget(target);
        for (let row = 0; row < 4; ++row) {
            geometry.setDrawRange(row === 1 ? 3 : 0, row === 1 ? 12 : Infinity);
            scene.overrideMaterial = row === 2 ? override : null;
            mesh.morphTargetInfluences[0] = row === 2 ? 1 : 0;
            mesh.material = row === 3 ? scalar : materials;
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        return { width, height: height * 4, pixels: Array.from(pixels), revision: THREE.REVISION };
    } finally {
        for (const material of [...materials, override, scalar, background.material]) material.dispose();
        background.geometry.dispose();
        geometry.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Capture absolute position, normal and RGBA morphs through stock Three.js. */
function CaptureMorphColors() {
    const width = 96, height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const camera = new THREE.OrthographicCamera(0, 96, 64, 0, 0.1, 12);
    camera.position.z = 4;
    renderer.setClearColor(new THREE.Color().setRGB(0.04, 0.05, 0.12), 1);
    const geometry = new THREE.BufferGeometry();
    const positions = [8, 20, 0, 40, 20, 0, 40, 44, 0, 8, 44, 0,
        53, 20, 0, 85, 20, 0, 85, 44, 0, 53, 44, 0];
    const repeat = (value, stride) =>
        new THREE.Float32BufferAttribute(Array.from({ length: 8 }, () => value).flat(), stride);
    geometry.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
    geometry.setAttribute("normal", repeat([0, 0, 1], 3));
    geometry.setAttribute("color", repeat([0.25, 0.40, 0.65, 0.75], 4));
    geometry.setIndex([0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7]);
    geometry.addGroup(0, 6, 0);
    geometry.addGroup(6, 6, 1);
    geometry.morphAttributes.position = [[4, 0, 0], [-2, 4, 0]].map(shift =>
        new THREE.Float32BufferAttribute(positions.map((value, i) => value + shift[i % 3]), 3));
    geometry.morphAttributes.normal = [repeat([0, 0.6, 0.8], 3), repeat([0.6, 0, 0.8], 3)];
    geometry.morphAttributes.color = [
        repeat([0.72, 0.18, 0.5, 0.3], 4), repeat([0.30, 0.68, 0.2, 0.6], 4),
    ];
    const materials = [
        new THREE.MeshBasicMaterial({ vertexColors: true, transparent: true, depthWrite: false }),
        new THREE.MeshNormalMaterial(),
    ];
    const mesh = new THREE.Mesh(geometry, materials);
    const scene = new THREE.Scene();
    scene.add(mesh);
    const weights = [[0, 0], [0.5, 0.25], [1, -0.25]];
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * weights.length);
    try {
        renderer.setRenderTarget(target);
        for (const [row, pose] of weights.entries()) {
            mesh.morphTargetInfluences[0] = pose[0];
            mesh.morphTargetInfluences[1] = pose[1];
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        return { width, height: height * weights.length, pixels: Array.from(pixels), revision: THREE.REVISION };
    } finally {
        for (const material of materials) material.dispose();
        geometry.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Capture mixed pose rows for one target encoding on stock Three.js. */
function CaptureInstanceMorphEncoding(absolute) {
    const width = 128, height = 96, count = 12;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const camera = new THREE.OrthographicCamera(0, 128, 96, 0, 0.1, 12);
    camera.position.z = 4;
    renderer.setClearColor(new THREE.Color().setRGB(0.04, 0.05, 0.12), 1);
    const geometry = new THREE.BufferGeometry();
    const repeat = (value, stride) =>
        new THREE.Float32BufferAttribute(Array.from({ length: 8 }, () => value).flat(), stride);
    const positions = [
        -8, -5, 0, -1, -5, 0, -1, 5, 0, -8, 5, 0,
        1, -5, 0, 8, -5, 0, 8, 5, 0, 1, 5, 0,
    ];
    const base = [0.7, 0.24, 0.25, 1];
    geometry.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
    geometry.setAttribute("normal", repeat([0, 0, 1], 3));
    geometry.setAttribute("color", repeat(base, 4));
    geometry.setIndex([0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7]);
    geometry.addGroup(0, 6, 0);
    geometry.addGroup(6, 6, 1);
    geometry.morphTargetsRelative = !absolute;
    geometry.morphAttributes.position = [[4, 4, 0], [-4, -3, 0]].map(delta => absolute
        ? new THREE.Float32BufferAttribute(positions.map((value, i) => value + delta[i % 3]), 3)
        : repeat(delta, 3));
    geometry.morphAttributes.normal = [repeat([0, 0.6, absolute ? 0.8 : -0.2], 3),
        repeat([0.6, 0, absolute ? 0.8 : -0.2], 3)];
    geometry.morphAttributes.color = [[-0.25, 0.36, 0.1, -0.65], [-0.10, 0.1, 0.28, -0.2]]
        .map(delta => repeat(absolute ? delta.map((value, i) => value + base[i]) : delta, 4));
    const materials = [
        new THREE.MeshBasicMaterial({ vertexColors: true, alphaTest: 0.5 }),
        new THREE.MeshNormalMaterial(),
    ];
    const mesh = new THREE.InstancedMesh(geometry, materials, count);
    const source = new THREE.Mesh(geometry, materials);
    const scene = new THREE.Scene();
    scene.add(mesh);
    const defaultPoses = [[0, 0], [1, 0], [0, 1], [0.5, 0.25]];
    for (let slot = 0; slot < count; ++slot) {
        const x = 16 + 32 * (slot % 4), y = 16 + 32 * Math.floor(slot / 4);
        mesh.setMatrixAt(slot, new THREE.Matrix4().makeTranslation(x, y, 0));
        mesh.setColorAt(slot, new THREE.Color().setRGB(
            0.75, slot % 2 ? 0.75 : 0.5, slot === 2 ? 0 : 0.875));
        source.morphTargetInfluences = defaultPoses[slot % 4].slice();
        mesh.setMorphAt(slot, source);
    }
    mesh.instanceColor.needsUpdate = true;
    mesh.instanceMatrix.needsUpdate = true;
    mesh.frustumCulled = false;
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * 2);
    try {
        renderer.setRenderTarget(target);
        for (let row = 0; row < 2; ++row) {
            if (row === 1) {
                for (const [slot, pose] of [[0, [0.35, 0]], [3, [0.35, 0]], [1, [-0.25, 0.75]]]) {
                    source.morphTargetInfluences = pose;
                    mesh.setMorphAt(slot, source);
                }
                mesh.count = count - 1;
            }
            mesh.morphTexture.needsUpdate = true;
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        return { width, height: height * 2, pixels: Array.from(pixels), revision: THREE.REVISION };
    } finally {
        mesh.dispose();
        for (const material of materials) material.dispose();
        geometry.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Stack the relative and absolute target captures for byte comparison. */
function CaptureInstanceMorphs() {
    const relative = CaptureInstanceMorphEncoding(false);
    const absolute = CaptureInstanceMorphEncoding(true);
    return {
        ...relative,
        height: relative.height + absolute.height,
        pixels: relative.pixels.concat(absolute.pixels),
    };
}

/** @brief Capture the material coverage produced by the stock four-sample WebGL target. */
function CaptureAlphaToCoverage() {
    const width = 96, height = 64;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    renderer.localClippingEnabled = true;
    const target = new THREE.WebGLRenderTarget(width, height, { samples: 4 });
    const scene = new THREE.Scene();
    const camera = new THREE.OrthographicCamera(-1.5, 1.5, 1, -1, 0.1, 12);
    camera.position.z = 4;
    const geometry = new THREE.PlaneGeometry(4, 3);
    const ramp = new Uint8Array(16 * 4).fill(255);
    for (let x = 0; x < 16; ++x) ramp[x * 4 + 3] = 17 * x;
    const map = new THREE.DataTexture(ramp, 16, 1);
    map.minFilter = map.magFilter = THREE.LinearFilter;
    map.needsUpdate = true;
    const clippingPlanes = [new THREE.Plane(new THREE.Vector3(1, 0.27, 0), -0.021).normalize()];
    const materials = [
        new THREE.MeshBasicMaterial({ color: 0xff0000, clippingPlanes }),
        new THREE.MeshBasicMaterial({ color: 0xff0000, clippingPlanes, alphaToCoverage: true }),
        new THREE.MeshBasicMaterial({ color: 0xff0000, map, alphaTest: 0.474, alphaToCoverage: true }),
        new THREE.MeshStandardMaterial({ color: 0, emissive: 0xff0000, map,
            alphaTest: 0.474, alphaToCoverage: true }),
    ];
    const foreground = new THREE.Mesh(geometry, materials[0]);
    foreground.position.z = 0.4;
    const background = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ color: 0x0000ff }));
    background.position.z = -0.4;
    background.renderOrder = 1;
    scene.add(foreground, background);
    const gl = renderer.getContext();
    let state;
    foreground.onAfterRender = () => {
        state = { samples: gl.getParameter(gl.SAMPLES), coverage: gl.isEnabled(gl.SAMPLE_ALPHA_TO_COVERAGE) };
    };
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * materials.length);
    try {
        for (const [row, material] of materials.entries()) {
            // WebGL readback binds the resolve framebuffer. Rebind the multisample draw
            // attachment before drawing each new state into the same target.
            renderer.setRenderTarget(target);
            foreground.material = material;
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            let partial = 0;
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    const to = ((row * height + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                    if (rgba[from] > 1 && rgba[from + 2] > 1) ++partial;
                }
            }
            if (state.samples !== 4 || state.coverage !== (row !== 0) ||
                (row === 0 ? partial !== 0 : partial < 12)) {
                throw new Error(`Coverage row ${row} resolved ${partial} mixed pixels with state ${JSON.stringify(state)}`);
            }
        }
        return { width, height: height * materials.length, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const material of materials) material.dispose();
        background.material.dispose();
        geometry.dispose();
        map.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Capture all SSAA levels with the stock pass and half-float color attachments. */
function CaptureSceneSsaa() {
    const width = msaaWidth;
    const height = msaaHeight;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    renderer.setClearColor(0, 0);
    renderer.toneMapping = THREE.NoToneMapping;
    const scene = new THREE.Scene();
    const meshes = AddCoverageTriangles(scene);
    const ortho = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.1, 10);
    const perspective = new THREE.PerspectiveCamera(45, width / height, 0.1, 10);
    ortho.position.z = perspective.position.z = 3;
    const pass = new SSAARenderPass(scene, ortho);
    const half = new THREE.WebGLRenderTarget(width, height, {
        type: THREE.HalfFloatType, depthBuffer: false,
    });
    const output = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const copy = new TexturePass(half.texture);
    const poses = [[ortho, 0], [ortho, 1], [ortho, 2, false], [ortho, 3],
        [ortho, 4], [ortho, 5], [perspective, 3], [perspective, 5]];
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * poses.length);
    try {
        for (const [row, [camera, level, unbiased = true]] of poses.entries()) {
            pass.camera = camera;
            pass.sampleLevel = level;
            pass.unbiased = unbiased;
            pass.render(renderer, half, output);
            // Convert the accumulated linear half-float result to readback bytes.
            copy.render(renderer, null, output);
            renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    const to = ((row * height + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                }
            }
            if (renderer.getContext().getError() !== 0) {
                throw new Error(`Reading the Three.js SSAA level ${level} failed`);
            }
        }
        return { width, height: height * poses.length, revision: THREE.REVISION,
            pixels: Array.from(pixels) };
    } finally {
        for (const resource of [pass, copy, half, output]) resource.dispose();
        for (const mesh of meshes) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        renderer.dispose();
    }
}

/** @brief Capture the original progressive TAA pass through convergence, fallback and restart. */
function CaptureSceneTaa() {
    const width = msaaWidth;
    const height = msaaHeight;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    renderer.setClearColor(0, 0);
    renderer.toneMapping = THREE.NoToneMapping;
    const scene = new THREE.Scene();
    const meshes = AddCoverageTriangles(scene);
    const camera = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.1, 10);
    camera.position.z = 3;
    const pass = new TAARenderPass(scene, camera);
    const half = new THREE.WebGLRenderTarget(width, height, { type: THREE.HalfFloatType });
    const output = new THREE.WebGLRenderTarget(width, height, { depthBuffer: false });
    const copy = new TexturePass(half.texture);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * 8);
    let row = 0;
    const capture = () => {
        // Keep the original half-float result until the final readback conversion.
        copy.render(renderer, null, output);
        renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const from = ((height - y - 1) * width + x) * 4;
                const to = ((row * height + y) * width + x) * 3;
                pixels.set(rgba.subarray(from, from + 3), to);
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error(`Reading the Three.js TAA row ${row} failed`);
        }
        ++row;
    };
    try {
        pass.accumulate = true;
        pass.sampleLevel = 1;
        for (let update = 1; update <= 17; ++update) {
            pass.render(renderer, half, output);
            if ((update & (update - 1)) === 0 || update === 17) capture();
        }
        pass.accumulate = false;
        pass.sampleLevel = 2;
        pass.unbiased = false;
        pass.render(renderer, half, output);
        capture();
        pass.accumulate = true;
        pass.render(renderer, half, output);
        capture();
        return { width, height: height * row, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const resource of [pass, copy, half, output]) resource.dispose();
        for (const mesh of meshes) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        renderer.dispose();
    }
}

/**
 * @brief Capture stock Line2 and LineSegments2 with the same colors, cameras and view extents.
 */
async function CaptureWideLines() {
    const [{ Line2 }, { LineGeometry }, { LineMaterial }, { LineSegments2 }, { LineSegmentsGeometry }] =
        await Promise.all(["Line2", "LineGeometry", "LineMaterial", "LineSegments2", "LineSegmentsGeometry"]
            .map(name => import("three/addons/lines/" + name + ".js")));
    const width = 128;
    const height = 96;
    const resources = [];
    const makeLine = (points, settings, colors, independent = false) => {
        const native = independent ? new LineSegmentsGeometry() : new LineGeometry();
        native.setPositions(points.flat());
        if (colors) native.setColors(colors.flat());
        const material = new LineMaterial({ ...settings, vertexColors: Boolean(colors) });
        const line = independent ? new LineSegments2(native, material) : new Line2(native, material);
        line.computeLineDistances();
        line.frustumCulled = false;
        resources.push(native, material);
        return line;
    };
    const color = (r, g, b) => new THREE.Color().setRGB(r, g, b);
    const ortho = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.1, 1000);
    const perspective = new THREE.PerspectiveCamera(60, width / height, 0.1, 1000);
    ortho.position.z = perspective.position.z = 4;

    const flat = new THREE.Scene();
    flat.add(makeLine([[-1.5, 0.75, 0], [-0.25, 0.75, 0], [0.75, 0.25, 0], [1.5, 0.625, 0]],
        { linewidth: 9.5 }, [[1, 0.25, 0], [0.125, 1, 0.875], [0.375, 0.25, 1], [1, 0.75, 0.125]]));
    const cube = new THREE.BoxGeometry(0.33, 0.42, 0.125);
    const mask = new THREE.MeshBasicMaterial({ color: color(0, 0, 1) });
    const blocker = new THREE.Mesh(cube, mask);
    blocker.position.set(0, 0.625, 1);
    flat.add(blocker);
    resources.push(cube, mask);

    const dashed = new THREE.Scene();
    const dashStyle = { linewidth: 7.5, dashed: true, dashScale: 1.25, dashOffset: -0.1,
        dashSize: 0.375, gapSize: 0.25 };
    dashed.add(makeLine([[-1.5, 0.625, 0], [-0.5, 0.625, 0], [-0.5, -0.5, 0], [0.9, -0.5, 0]],
        { ...dashStyle, color: color(0.125, 1, 0.5) }));
    dashed.add(makeLine([[-1.5, -1, 0], [-0.75, -1, 0], [0.25, -1, 0], [1.25, -1, 0]],
        { ...dashStyle, color: color(1, 0.45, 0.125), opacity: 0.5, transparent: true,
            depthWrite: false }, undefined, true));
    dashed.add(makeLine([[0.75, 0.625, 0], [1.5, 0.625, 0], [1.5, 0.125, 0], [0.75, 0.125, 0],
        [0.75, 0.625, 0]], { linewidth: 3.5, color: color(1, 0.75, 0.25) }));

    const world = new THREE.Scene();
    world.add(makeLine([[-1.25, 0.75, 0], [1.25, 0.75, 0], [-1.25, -0.9, -3], [1.25, -0.9, -3]],
        { linewidth: 0.35, worldUnits: true },
        [[0.9, 0.3, 0.2], [0.9, 0.3, 0.2], [0.25, 0.6, 0.95], [0.25, 0.6, 0.95]], true));
    world.add(makeLine([[-1.25, 0, -0.5], [1.25, 0, -0.5]],
        { linewidth: 0.175, worldUnits: true, dashed: true, dashSize: 0.4, gapSize: 0.175,
            dashOffset: 0.0375, color: color(0.55, 0.8, 0.33) }));
    const near = new THREE.Scene();
    near.add(makeLine([[-2, 0, 0], [0.6, 0, 4.4]], { linewidth: 7.5, color: color(1, 0.625, 0.125) }));
    const poses = [[flat, ortho, 1], [flat, ortho, 2], [dashed, ortho, 1],
        [world, perspective, 1], [world, ortho, 1], [near, perspective, 1]];

    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const output = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3 * poses.length);
    renderer.setClearColor(color(12 / 255, 20 / 255, 28 / 255), 1);
    try {
        for (const [row, [scene, camera, ratio]] of poses.entries()) {
            renderer.setPixelRatio(ratio);
            renderer.setSize(width / ratio, height / ratio, false);
            renderer.setRenderTarget(output);
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    const to = ((row * height + y) * width + x) * 3;
                    pixels.set(rgba.subarray(from, from + 3), to);
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js wide-line fixture failed");
        }
        return { width, height: height * poses.length, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const resource of resources) resource.dispose();
        output.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Integrate stock r187 Line2 silhouettes over a 16 × 16 grid per output pixel.
 * @return Linear RGB coverage reference for the native single-sample shader.
 */
async function CaptureWideLineAntialias() {
    const [{ Line2 }, { LineGeometry }, { LineMaterial }] = await Promise.all(
        ["Line2", "LineGeometry", "LineMaterial"].map(name => import(`three/addons/lines/${name}.js`)));
    const width = 128;
    const height = 96;
    const scale = 16;
    const scene = new THREE.Scene();
    const camera = new THREE.OrthographicCamera(0, width, height, 0, 0.1, 20);
    camera.position.z = 4;
    const color = (r, g, b) => new THREE.Color().setRGB(r, g, b);
    const addStroke = (start, end, settings) => {
        const geometry = new LineGeometry();
        geometry.setPositions([...start, ...end]);
        const line = new Line2(geometry, new LineMaterial(settings));
        line.computeLineDistances();
        scene.add(line);
    };
    addStroke([13.25, 75.75, 0], [111.5, 61.25, 0], { linewidth: 7.5, color: color(1, 0.25, 0.125) });
    addStroke([15.25, 48, 0], [112.5, 48, 0], { linewidth: 0.25, color: color(0.25, 1, 0.5) });
    addStroke([17.125, 40.5, 0], [113.25, 30.75, 0], { linewidth: 4.5, color: color(1, 0.75, 0.25),
        dashed: true, dashSize: 9.75, gapSize: 4.5, dashOffset: -1.25, opacity: 0.65, transparent: true });
    addStroke([20.375, 20.25, 0], [106, 9.625, 0],
        { linewidth: 4.25, worldUnits: true, color: color(0.25, 0.6, 1) });
    const addBlocker = (width, height, color, position) => {
        const geometry = new THREE.BoxGeometry(width, height, 0.25);
        const mesh = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ color }));
        mesh.position.set(...position);
        scene.add(mesh);
    };
    addBlocker(16, 16, color(0.125, 0.25, 0.75), [53, 70, -1]);
    addBlocker(10, 14, color(0, 0, 1), [87, 65, 1]);

    // Render the stock hard-edged material at higher density and average linear pixel samples.
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const target = new THREE.WebGLRenderTarget(width * scale, height * scale);
    const rgba = new Uint8Array(target.width * target.height * 4);
    const pixels = new Uint8Array(width * height * 3);
    try {
        renderer.setPixelRatio(scale);
        renderer.setSize(width, height, false);
        renderer.setClearColor(color(12 / 255, 20 / 255, 28 / 255), 1);
        renderer.setRenderTarget(target);
        renderer.render(scene, camera);
        renderer.readRenderTargetPixels(target, 0, 0, target.width, target.height, rgba);
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the supersampled Three.js wide-line fixture failed");
        }
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const sums = [0, 0, 0];
                for (let dy = 0; dy < scale; ++dy) {
                    const row = target.height - 1 - y * scale - dy;
                    for (let dx = 0; dx < scale; ++dx) {
                        const source = (row * target.width + x * scale + dx) * 4;
                        for (let channel = 0; channel < sums.length; ++channel) {
                            sums[channel] += rgba[source + channel];
                        }
                    }
                }
                pixels.set(sums.map(sum => Math.round(sum / (scale * scale))), (y * width + x) * 3);
            }
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const object of scene.children) {
            object.geometry.dispose();
            object.material.dispose();
        }
        target.dispose();
        renderer.dispose();
    }
}

/** @brief Apply the official r187 OutputPass to HalfFloat scene radiance before FXAA. */
function RenderHdrOutput(renderer, output) {
    const { scene, camera } = OutputFixture(output, 3);
    const hdr = new THREE.WebGLRenderTarget(output.width, output.height, { type: THREE.HalfFloatType });
    const display = new THREE.WebGLRenderTarget(output.width, output.height);
    const transform = new OutputPass();
    try {
        renderer.setRenderTarget(hdr);
        renderer.render(scene, camera);
        renderer.toneMapping = THREE.ACESFilmicToneMapping;
        renderer.toneMappingExposure = 0.72;
        renderer.outputColorSpace = THREE.SRGBColorSpace;
        transform.render(renderer, display, hdr);
        renderer.toneMapping = THREE.NoToneMapping;
        DrawFxaa(renderer, output, display.texture);
    } finally {
        transform.dispose();
        display.dispose();
        hdr.dispose();
    }
}

/**
 * @brief Read all stock tone-mapping curves from the real r187 OutputPass.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB contact sheet.
 */
function CaptureToneMapping() {
    const ramps = [[1, 1, 1], [1, 0.125, 0.015625], [0.0625, 1, 0.25], [0, 0.125, 1]];
    const curves = [THREE.NoToneMapping, THREE.LinearToneMapping, THREE.ReinhardToneMapping,
        THREE.CineonToneMapping, THREE.ACESFilmicToneMapping, THREE.AgXToneMapping,
        THREE.NeutralToneMapping, THREE.CustomToneMapping];
    const variants = [[0.75, THREE.SRGBColorSpace], [1.5, THREE.LinearSRGBColorSpace]];
    const columns = 40;
    const width = columns * 8;
    const tileHeight = ramps.length * 6;
    const height = tileHeight * curves.length * variants.length;

    // Use the same scene-linear, half-float swatches as the native retained CanvasView.
    const radiance = new Uint16Array(columns * ramps.length * 4);
    for (const [row, ramp] of ramps.entries()) {
        for (let column = 0; column < columns; ++column) {
            const power = column === 0 ? 0 : (1 + 0.25 * (column % 4)) * 2 ** (Math.floor(column / 4) - 6);
            const offset = ((ramps.length - 1 - row) * columns + column) * 4;
            radiance.set([...ramp.map(channel => THREE.DataUtils.toHalfFloat(channel * power)),
                THREE.DataUtils.toHalfFloat(1)], offset);
        }
    }
    const source = new THREE.DataTexture(radiance, columns, ramps.length,
        THREE.RGBAFormat, THREE.HalfFloatType);
    source.needsUpdate = true;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    const output = new THREE.WebGLRenderTarget(width, tileHeight, { depthBuffer: false });
    const pass = new OutputPass();
    // The shipped r187 custom function is an identity hook. Install the reference curve in
    // this OutputPass instance to exercise the stock exposure and transfer pipeline.
    const toneMappingChunk = THREE.ShaderChunk.tonemapping_pars_fragment.replace(
        /vec3\s+CustomToneMapping\(\s*vec3 color\s*\)\s*\{[^}]*\}/,
        `vec3 CustomToneMapping(vec3 color) {
            vec3 radiance = max(color * toneMappingExposure, vec3(0.0));
            float compression = 1.0 + 0.75 * dot(radiance, vec3(0.25, 0.5, 0.25));
            return min(radiance / compression, vec3(1.0));
        }`);
    if (toneMappingChunk === THREE.ShaderChunk.tonemapping_pars_fragment) {
        throw new Error("The pinned Three.js custom tone-mapping hook was not found");
    }
    pass.material.fragmentShader = pass.material.fragmentShader.replace(
        "#include <tonemapping_pars_fragment>", toneMappingChunk);
    const pixels = new Uint8Array(width * height * 3);
    const rgba = new Uint8Array(width * tileHeight * 4);
    try {
        for (const [curveIndex, curve] of curves.entries()) {
            renderer.toneMapping = curve;
            for (const [variant, [exposure, space]] of variants.entries()) {
                renderer.toneMappingExposure = exposure;
                renderer.outputColorSpace = space;
                pass.render(renderer, output, { texture: source });
                renderer.readRenderTargetPixels(output, 0, 0, width, tileHeight, rgba);
                const rowOffset = (curveIndex * variants.length + variant) * tileHeight;
                for (let y = 0; y < tileHeight; ++y) {
                    for (let x = 0; x < width; ++x) {
                        const src = ((tileHeight - 1 - y) * width + x) * 4;
                        const dst = ((rowOffset + y) * width + x) * 3;
                        pixels.set(rgba.subarray(src, src + 3), dst);
                    }
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js tone-mapping images failed");
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        source.dispose();
        pass.dispose();
        output.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render eight independent stock PointLight and SpotLight distance responses.
 * @return {object} RGB sheet with near-range cutoff, exponent and cone-edge controls.
 */
function CapturePunctualDecay() {
    const width = 96, height = 72, columns = 4;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    const target = new THREE.WebGLRenderTarget(width, height);
    const camera = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.1, 20);
    camera.position.z = 5;
    const panel = Panel(false);
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    const tint = rgb(1, 0.72, 0.56), surface = rgb(0.51, 0.61, 0.71);
    const pointDecay = [0, 0.9, 2, 3.7], spotDecay = [0, 1.35, 2, 3.2];
    const ranges = [0, 2.1, 0, 2.35];
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * columns * height * 2 * 3);
    try {
        for (let row = 0; row < 2; ++row) {
            for (let column = 0; column < columns; ++column) {
                const scene = new THREE.Scene();
                for (let i = 0; i < column * 2 + row; ++i) {
                    const dark = new THREE.PointLight(0x000000, 1, 0);
                    dark.position.z = 2;
                    scene.add(dark);
                }
                const spot = row === 1;
                const material = spot
                    ? new THREE.MeshPhongMaterial({
                        color: surface, shininess: 22, specular: rgb(0.17, 0.24, 0.31),
                    }) : new THREE.MeshLambertMaterial({ color: surface });
                const receiver = new THREE.Mesh(panel, material);
                receiver.scale.set(4, 8, 1);
                const light = spot
                    ? new THREE.SpotLight(tint, 1, ranges[column], 0.69, column === 0 ? 0 : 0.57,
                        spotDecay[column])
                    : new THREE.PointLight(tint, 1, ranges[column], pointDecay[column]);
                light.power = spot ? 1.35 * Math.PI : 1.4 * 4 * Math.PI;
                if (spot) {
                    light.position.set(0.27, -0.14, 1.42);
                    light.target.position.set(-0.25, 0.13, 0);
                    scene.add(light.target);
                } else {
                    light.position.set(0.22, -0.11, 1.32);
                }
                scene.add(light, receiver);
                renderer.setRenderTarget(target);
                renderer.render(scene, camera);
                renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
                for (let y = 0; y < height; ++y) {
                    for (let x = 0; x < width; ++x) {
                        const src = ((height - 1 - y) * width + x) * 4;
                        const dst = ((row * height + y) * width * columns + column * width + x) * 3;
                        pixels.set(rgba.subarray(src, src + 3), dst);
                    }
                }
                material.dispose();
            }
        }
        return { width: width * columns, height: height * 2, revision: THREE.REVISION,
            pixels: Array.from(pixels) };
    } finally {
        target.dispose();
        panel.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture two rows of priority, geometry-depth and transmission sorting cases.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Reference RGB cells.
 */
function CaptureRenderOrder() {
    const width = 64, height = 48, columns = 3;
    const camera = new THREE.OrthographicCamera(-1.6, 1.6, 1.2, -1.2, 0.5, 12);
    camera.position.set(0, 0, 5);
    camera.lookAt(0, 0, 0);
    const geometry = new THREE.PlaneGeometry(1.7, 1.17);
    const offset = geometry.clone();
    offset.translate(0, 0, -1.5);
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    const red = rgb(1, 0, 0), green = rgb(0, 1, 0), blue = rgb(0, 0, 1);
    const surface = (color, z, order, opacity = 0.5, shape = geometry) => {
        const transparent = opacity < 1;
        const mesh = new THREE.Mesh(shape,
            new THREE.MeshBasicMaterial({ color, opacity, transparent, depthWrite: !transparent }));
        mesh.position.set(0.1, 0, z);
        mesh.renderOrder = order;
        return mesh;
    };

    const scenes = Array.from({ length: 6 }, () => new THREE.Scene());
    scenes[0].add(surface(blue, -0.4, 1.5), surface(red, 0.5, -0.5));
    const outer = new THREE.Group(), inner = new THREE.Group();
    const excluded = new THREE.Group(), middle = new THREE.Group();
    outer.renderOrder = 3;
    excluded.renderOrder = -4;
    excluded.layers.set(1);
    middle.renderOrder = 1;
    inner.add(surface(green, 0.7, 40));
    excluded.add(surface(red, 0.8, -20));
    middle.add(surface(blue, -0.5, -50));
    outer.add(excluded, inner);
    scenes[1].add(outer, middle);
    scenes[2].add(surface(red, 0.2, 0), surface(blue, 0.7, 0, 0.5, offset));
    const yellow = surface(rgb(1, 1, 0), 0, 0), laterBlue = surface(blue, 0, 0);
    scenes[3].add(laterBlue, yellow);
    scenes[4].add(surface(rgb(1, 0.25, 0), 0.3, 3, 1), surface(green, 0.3, -2, 1));

    const backdropGeometry = new THREE.PlaneGeometry(2.83, 1.86);
    const neutralGeometry = new THREE.PlaneGeometry(0.83, 1.17);
    const backdrop = surface(rgb(0.18, 0.55, 0.29), -1, 0, 1, backdropGeometry);
    backdrop.position.x = 0;
    const neutral = new THREE.Mesh(neutralGeometry,
        new THREE.MeshPhysicalMaterial({ transmission: 1, ior: 1, roughness: 0.035 }));
    neutral.position.set(-0.34, 0, 0.1);
    const tint = new THREE.Mesh(geometry, new THREE.MeshPhysicalMaterial({
        transmission: 1, ior: 1, roughness: 0.035,
        color: rgb(0.8, 0.25, 0.65), opacity: 0.5, transparent: true, depthWrite: false,
    }));
    tint.position.set(0.1, 0, 0.65);
    tint.renderOrder = -8;
    scenes[5].add(backdrop, surface(rgb(0.68, 0.2, 0.32), 0.35, -100, 0.4), neutral, tint);

    const renderer = new THREE.WebGLRenderer({ antialias: false });
    renderer.setClearColor(0, 1);
    const target = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * scenes.length * 3);
    try {
        for (const [cell, scene] of scenes.entries()) {
            renderer.setRenderTarget(target);
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            const row = Math.floor(cell / columns), column = cell % columns;
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const source = ((height - y - 1) * width + x) * 4;
                    const target = ((row * height + y) * width * columns + column * width + x) * 3;
                    pixels.set(rgba.subarray(source, source + 3), target);
                }
            }
        }
        return { width: width * columns, height: height * scenes.length / columns,
            revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const scene of scenes) scene.traverse(node => node.material?.dispose());
        for (const shape of [geometry, offset, backdropGeometry, neutralGeometry]) shape.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Read a native WebGL render target as top-down linear RGB.
 * @param {THREE.Scene} scene Fixture containing the meshes under comparison.
 * @param {THREE.Camera} camera Fixture projection and pose.
 * @param {number} width Render target width.
 * @param {number} height Render target height.
 * @param {number} clearAlpha Background clear alpha before drawing the fixture.
 * @param {number[][]} alphaChecks Optional top-down X, Y and expected alpha byte triples.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Linear RGB bytes.
 */
function CaptureLinearRaster(scene, camera, width, height, clearAlpha, alphaChecks = []) {
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    const target = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3);
    try {
        renderer.setClearColor(0, clearAlpha);
        renderer.setRenderTarget(target);
        renderer.render(scene, camera);
        renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
        for (const [x, y, expected] of alphaChecks) {
            const actual = rgba[((height - y - 1) * width + x) * 4 + 3];
            if (Math.abs(actual - expected) > 1) {
                throw new Error(`Expected alpha ${expected} at (${x}, ${y}), got ${actual}`);
            }
        }
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const source = ((height - y - 1) * width + x) * 4;
                pixels.set(rgba.subarray(source, source + 3), (y * width + x) * 3);
            }
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture the premultiplied material modes over two destination alpha values.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Linear RGB swatches.
 */
function CaptureMaterialBlending() {
    const width = 200, height = 80;
    const camera = new THREE.OrthographicCamera(-2.5, 2.5, 1, -1, 0.1, 10);
    camera.position.z = 4;
    const scene = new THREE.Scene();
    const background = new THREE.PlaneGeometry(0.9, 0.9);
    const foreground = new THREE.PlaneGeometry(0.7, 0.7);
    const modes = [THREE.NoBlending, THREE.NormalBlending, THREE.AdditiveBlending,
        THREE.SubtractiveBlending, THREE.MultiplyBlending];
    for (const [column, blending] of modes.entries()) {
        for (const translucent of [false, true]) {
            const y = translucent ? -0.5 : 0.5;
            const base = new THREE.Mesh(background, new THREE.MeshBasicMaterial({
                color: new THREE.Color(0.25, 0.5, 0.375), premultipliedAlpha: true,
                opacity: translucent ? 0.5 : 1, transparent: translucent, depthWrite: !translucent,
            }));
            const front = new THREE.Mesh(foreground, new THREE.MeshBasicMaterial({
                color: new THREE.Color(0.5, 0.25, 0.75), premultipliedAlpha: true,
                opacity: 0.5, transparent: true, depthWrite: false, blending,
            }));
            base.position.set(column - 2, y, 0);
            front.position.set(column - 2, y, 0.5);
            scene.add(base, front);
        }
    }
    try {
        return CaptureLinearRaster(scene, camera, width, height, 0);
    } finally {
        scene.traverse(node => node.material?.dispose());
        foreground.dispose();
        background.dispose();
    }
}

/**
 * @brief Blend premultiplied fragments using the stock separate WebGL factors and equations.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Eight RGB swatches.
 */
function CaptureCustomBlending() {
    const camera = new THREE.OrthographicCamera(-4, 4, 2, -2, 0.5, 12);
    camera.position.z = 4;
    const scene = new THREE.Scene();
    const base = new THREE.PlaneGeometry(1.75, 1.75);
    const front = new THREE.PlaneGeometry(1.25, 1.25);
    const constants = (source, destination, red, green, blue, alpha) => ({
        blendSrc: source, blendDst: destination,
        blendColor: new THREE.Color(red, green, blue), blendAlpha: alpha,
    });
    const styles = [
        { blendSrc: THREE.OneFactor, blendDst: THREE.OneFactor,
            blendEquation: THREE.SubtractEquation, blendEquationAlpha: THREE.MaxEquation },
        { blendSrc: THREE.OneFactor, blendDst: THREE.OneFactor,
            blendEquation: THREE.ReverseSubtractEquation, blendEquationAlpha: THREE.SubtractEquation,
            blendSrcAlpha: THREE.OneFactor, blendDstAlpha: THREE.ZeroFactor },
        { blendSrc: THREE.ZeroFactor, blendDst: THREE.ZeroFactor, blendEquation: THREE.MinEquation },
        { blendSrc: THREE.ZeroFactor, blendDst: THREE.ZeroFactor,
            blendEquation: THREE.MaxEquation, blendEquationAlpha: THREE.MinEquation },
        constants(THREE.ConstantColorFactor, THREE.OneMinusConstantColorFactor, 0.25, 0.5, 0.75, 0.5),
        constants(THREE.ConstantColorFactor, THREE.OneMinusConstantColorFactor, 0.75, 0.25, 0.5, 0.25),
        constants(THREE.ConstantAlphaFactor, THREE.OneMinusConstantAlphaFactor, 0.125, 0.25, 0.5, 0.75),
        { blendSrc: THREE.SrcAlphaSaturateFactor, blendDst: THREE.DstAlphaFactor,
            blendDstAlpha: THREE.ZeroFactor },
    ];
    const opacities = [0.5, 0.5, 0.25, 0.75, 0.5, 0.5, 0.5, 0.75];
    const alphas = [128, 128, 64, 128, 128, 128, 128, 191];
    const alphaChecks = [];
    for (const [i, settings] of styles.entries()) {
        const x = 2 * (i % 4) - 3, y = i < 4 ? 1 : -1;
        const background = new THREE.Mesh(base, new THREE.MeshBasicMaterial({
            color: new THREE.Color(0.25, 0.5, 0.375), opacity: 0.5, transparent: true,
            premultipliedAlpha: true, depthWrite: false,
        }));
        const surface = new THREE.Mesh(front, new THREE.MeshBasicMaterial({
            color: new THREE.Color(0.5, 0.25, 0.75), opacity: opacities[i], transparent: true,
            premultipliedAlpha: true, depthWrite: false, blending: THREE.CustomBlending, ...settings,
        }));
        background.position.set(x, y, 0);
        surface.position.set(x, y, 0.5);
        surface.renderOrder = 1;
        scene.add(background, surface);
        alphaChecks.push([32 + 64 * (i % 4), 32 + 64 * Math.floor(i / 4), alphas[i]]);
    }
    try {
        return CaptureLinearRaster(scene, camera, 256, 128, 0, alphaChecks);
    } finally {
        scene.traverse(node => node.material?.dispose());
        front.dispose();
        base.dispose();
    }
}

/**
 * @brief Capture the original Three.js depth functions and write behavior in one render target.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Depth swatches.
 */
function CaptureDepthFunctions() {
    const camera = new THREE.OrthographicCamera(-4, 4, 2.5, -2.5, 0.5, 12);
    camera.position.z = 4;
    const scene = new THREE.Scene();
    // Match the native fixture's pixel-aligned edges.
    const panel = new THREE.PlaneGeometry(0.875, 0.875);
    const overlay = new THREE.PlaneGeometry(0.75, 0.75);
    const probe = new THREE.PlaneGeometry(0.5, 0.5);
    const functions = [THREE.NeverDepth, THREE.LessDepth, THREE.EqualDepth, THREE.LessEqualDepth,
        THREE.GreaterDepth, THREE.NotEqualDepth, THREE.GreaterEqualDepth, THREE.AlwaysDepth];
    const add = (geometry, x, y, z, order, settings) => {
        const surface = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial(settings));
        surface.position.set(x, y, z);
        surface.renderOrder = order;
        scene.add(surface);
    };
    for (const [column, depthFunc] of functions.entries()) {
        for (let row = 0; row < 5; ++row) {
            const x = column - 3.5, y = 2 - row;
            add(panel, x, y, 0, 0, { color: 0x0000ff });
            add(overlay, x, y, Math.max(1 - row, -1), 1,
                { color: 0x00ff00, depthFunc, depthTest: row !== 3, depthWrite: true });
            if (row >= 3) {
                add(probe, x, y, -0.5, 2, { color: 0xff0000, depthFunc: THREE.LessDepth });
            }
        }
    }
    try {
        return CaptureLinearRaster(scene, camera, 256, 160, 1);
    } finally {
        scene.traverse(node => node.material?.dispose());
        panel.dispose();
        overlay.dispose();
        probe.dispose();
    }
}

/**
 * @brief Reproduce the native fixture using the stock material color write property.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Color swatches.
 */
function CaptureColorWrite() {
    const camera = new THREE.OrthographicCamera(-4, 4, 2, -2, 0.5, 12);
    camera.position.z = 4;
    const scene = new THREE.Scene();
    const panel = new THREE.PlaneGeometry(1.75, 1.75);
    const mask = new THREE.PlaneGeometry(1.5, 1.5);
    const probe = new THREE.PlaneGeometry(1, 1);
    const place = (geometry, x, y, z, order, settings, Material = THREE.MeshBasicMaterial) => {
        const surface = new THREE.Mesh(geometry, new Material({ premultipliedAlpha: true, ...settings }));
        surface.position.set(x, y, z);
        surface.renderOrder = order;
        scene.add(surface);
    };
    for (let column = 0; column < 4; ++column) {
        const x = 2 * column - 3;
        place(panel, x, 1, 0, 0, { color: 0x0000ff });
        place(mask, x, 1, 1, 1, { color: 0xff0000, colorWrite: false, depthWrite: column !== 1,
            depthTest: column !== 2, depthFunc: column === 3 ? THREE.NeverDepth : THREE.LessEqualDepth });
        place(probe, x, 1, 0.5, 2, { color: 0x00ff00 });
    }
    const additive = { color: 0xff0000, opacity: 0.5, transparent: true, depthWrite: true,
        colorWrite: false, blending: THREE.AdditiveBlending };
    place(mask, -3, -1, 1, 1, additive);
    place(panel, -1, -1, 0, 0, { color: 0x0000ff, opacity: 0.5, transparent: true, depthWrite: false });
    place(mask, -1, -1, 1, 1, additive);
    place(probe, -1, -1, 0.5, 2, { color: 0x00ff00, opacity: 0.5, transparent: true, depthWrite: false });
    place(panel, 1, -1, 0, 0, { color: 0x0000ff });
    place(mask, 1, -1, 1, 1, { color: 0xff0000 });
    place(probe, 1, -1, 0.5, 2, { color: 0x00ff00 });

    // Left texel rejects depth, right texel writes depth but contributes no shaded color.
    const cutout = new THREE.DataTexture(new Uint8Array([255, 255, 255, 0, 255, 255, 255, 255]), 2, 1);
    cutout.needsUpdate = true;
    place(panel, 3, -1, 0, 0, { color: 0x0000ff });
    place(mask, 3, -1, 1, 1, { map: cutout, alphaTest: 0.5, colorWrite: false }, THREE.MeshStandardMaterial);
    place(probe, 3, -1, 0.5, 2, { color: 0x00ff00 });
    try {
        return CaptureLinearRaster(scene, camera, 256, 128, 0, [[32, 96, 0], [96, 96, 128]]);
    } finally {
        scene.traverse(node => node.material?.dispose());
        cutout.dispose();
        probe.dispose();
        mask.dispose();
        panel.dispose();
    }
}

/**
 * @brief Compare constant and slope-dependent polygon offsets in the stock WebGL rasterizer.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Bias test swatches.
 */
function CapturePolygonOffset() {
    const camera = new THREE.OrthographicCamera(-4, 4, 3, -3, 0.5, 12);
    camera.position.z = 4;
    const scene = new THREE.Scene();
    const flat = new THREE.PlaneGeometry(1.5, 1.5);
    const slope = flat.clone();
    const probe = new THREE.PlaneGeometry(1, 1);
    const positions = slope.attributes.position;
    for (let i = 0; i < positions.count; ++i) {
        positions.setZ(i, 0.5 * positions.getX(i));
    }
    const place = (geometry, x, y, order, color, settings = {}) => {
        const surface = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ color, ...settings }));
        surface.position.set(x, y, 0);
        surface.renderOrder = order;
        scene.add(surface);
    };
    const units = [0, -4, 4, -4];
    const factor = [0, -2, 2, 2];
    const slopeComparison = [THREE.LessDepth, THREE.LessDepth, THREE.LessEqualDepth, THREE.GreaterDepth];
    for (let column = 0; column < 4; ++column) {
        const x = 2 * column - 3;
        place(flat, x, 2, 0, 0x0000ff);
        place(flat, x, 2, 1, 0xff0000, { polygonOffset: column !== 3, polygonOffsetUnits: units[column],
            depthFunc: column === 2 ? THREE.LessEqualDepth : THREE.LessDepth });

        place(slope, x, 0, 0, 0x0000ff);
        place(slope, x, 0, 1, 0xff0000, { polygonOffset: true, polygonOffsetFactor: factor[column],
            depthFunc: slopeComparison[column] });

        // A third coplanar draw reveals whether adjusted depth was also stored.
        place(flat, x, -2, 0, 0x0000ff);
        place(flat, x, -2, 1, 0xff0000, { polygonOffset: true, polygonOffsetUnits: -4,
            depthWrite: column !== 1, colorWrite: column !== 2, depthTest: column !== 3 });
        place(probe, x, -2, 2, 0x00ff00);
    }
    try {
        return CaptureLinearRaster(scene, camera, 256, 192, 1);
    } finally {
        scene.traverse(node => node.material?.dispose());
        probe.dispose();
        slope.dispose();
        flat.dispose();
    }
}

/**
 * @brief Render independent orthographic scenes as vertical RGB cells.
 * @param {THREE.Scene[]} scenes Scene objects in output order.
 * @param {boolean} shadows Whether the fixture needs hard shadow maps.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Packed RGB cells.
 */
function CaptureRasterStateRows(scenes, shadows = false) {
    const width = 64, height = 48;
    const camera = new THREE.OrthographicCamera(-1.6, 1.6, 1.2, -1.2, 0.5, 12);
    camera.position.z = 5;
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    renderer.outputColorSpace = THREE.LinearSRGBColorSpace;
    if (shadows) {
        renderer.shadowMap.enabled = true;
        renderer.shadowMap.type = THREE.BasicShadowMap;
    }
    renderer.setSize(width, height);
    const target = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * scenes.length * 3);
    try {
        for (const [cell, scene] of scenes.entries()) {
            renderer.setRenderTarget(target);
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            // Read WebGL rows in reverse to match the top-down native capture.
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const source = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(source, source + 3),
                        ((cell * height + y) * width + x) * 3);
                }
            }
        }
        return { width, height: height * scenes.length, revision: THREE.REVISION,
            pixels: Array.from(pixels) };
    } finally {
        for (const scene of scenes) scene.traverse(node => node.material?.dispose());
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture independent depth testing and writing with stock material options.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Four RGB cells.
 */
function CaptureDepthControls() {
    const geometry = new THREE.PlaneGeometry(1.7, 1.17);
    const red = 0xff0000, green = 0x00ff00, blue = 0x0000ff;
    const mesh = (color, z, order, options = {}) => {
        const object = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ color, ...options }));
        object.position.z = z;
        object.renderOrder = order;
        return object;
    };
    const scenes = Array.from({ length: 4 }, () => new THREE.Scene());
    scenes[0].add(mesh(blue, 0, 0), mesh(red, -0.5, 1, { depthTest: false }));
    scenes[1].add(mesh(blue, 0, 0), mesh(red, 0.8, 1, { depthTest: false, depthWrite: true }),
        mesh(green, 0.4, 2));
    const narrow = mesh(green, 0.4, 2);
    narrow.scale.x = 0.5;
    scenes[2].add(mesh(blue, 0, 0), mesh(red, 0.8, 1, { depthWrite: false }), narrow);
    scenes[3].add(mesh(blue, 0, 0), mesh(red, 0.8, 1,
        { transparent: true, opacity: 0.5, depthWrite: true }),
        mesh(green, 0.4, 2, { transparent: true, opacity: 0.5, depthWrite: false }));
    try {
        return CaptureRasterStateRows(scenes);
    } finally {
        geometry.dispose();
    }
}

/**
 * @brief Capture WebGLRenderer's face splitting, winding, overlap and normal behavior.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Six RGB cells.
 */
function CaptureTransparentFaces() {
    const shell = new THREE.BufferGeometry();
    shell.setIndex([0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6]);
    shell.setAttribute("position", new THREE.Float32BufferAttribute([
        -0.85, -0.585, 0.32, 0.85, -0.585, 0.32, 0.85, 0.585, 0.32, -0.85, 0.585, 0.32,
        -0.85, -0.585, -0.32, 0.85, -0.585, -0.32, 0.85, 0.585, -0.32, -0.85, 0.585, -0.32,
    ], 3));
    shell.setAttribute("color", new THREE.Float32BufferAttribute([
        1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0,
        0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1,
    ], 3));
    shell.setAttribute("normal", new THREE.Float32BufferAttribute([
        0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1,
        0, -0.6, -0.8, 0, -0.6, -0.8, 0, -0.6, -0.8, 0, -0.6, -0.8,
    ], 3));
    const triangles = shell.toNonIndexed();
    const blockerShape = new THREE.PlaneGeometry(0.72, 1.6);
    const overlayShape = new THREE.PlaneGeometry(1.7, 1.17);
    const alpha = { transparent: true, side: THREE.DoubleSide, opacity: 0.5, depthWrite: false };
    const colored = (geometry = shell, forceSinglePass = false) => new THREE.Mesh(geometry,
        new THREE.MeshBasicMaterial({ ...alpha, vertexColors: true, forceSinglePass }));
    const scenes = Array.from({ length: 6 }, () => new THREE.Scene());
    scenes[0].add(colored(triangles));
    scenes[1].add(colored(shell, true));
    const mirrored = colored();
    mirrored.scale.x = -1;
    scenes[2].add(mirrored);
    const blocker = new THREE.Mesh(blockerShape, new THREE.MeshBasicMaterial({ color: 0x00ff00 }));
    blocker.position.x = 0.47;
    scenes[3].add(colored(), blocker);
    const overlay = new THREE.Mesh(overlayShape,
        new THREE.MeshBasicMaterial({ ...alpha, color: 0x00ff00 }));
    overlay.renderOrder = 1;
    scenes[4].add(overlay, colored());
    scenes[5].add(new THREE.Mesh(shell, new THREE.MeshNormalMaterial(alpha)));
    try {
        return CaptureRasterStateRows(scenes);
    } finally {
        for (const shape of [shell, triangles, blockerShape, overlayShape]) shape.dispose();
    }
}

/**
 * @brief Capture the stock double-sided glass backdrop with a straight-through ray and tinted rear.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Three RGB cells.
 */
function CaptureTransmissionBackfaces() {
    const shell = new THREE.BufferGeometry();
    shell.setIndex([0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6]);
    shell.setAttribute("position", new THREE.Float32BufferAttribute([
        -0.85, -0.6, 0.32, 0.85, -0.6, 0.32, 0.85, 0.6, 0.32, -0.85, 0.6, 0.32,
        -0.85, -0.6, -0.32, 0.85, -0.6, -0.32, 0.85, 0.6, -0.32, -0.85, 0.6, -0.32,
    ], 3));
    shell.setAttribute("normal", new THREE.Float32BufferAttribute([
        0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1,
        0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1,
    ], 3));
    shell.setAttribute("color", new THREE.Float32BufferAttribute([
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        0.25, 0.5, 0.75, 0.25, 0.5, 0.75, 0.25, 0.5, 0.75, 0.25, 0.5, 0.75,
    ], 3));
    const scenes = Array.from({ length: 3 }, (_, cell) => {
        const scene = new THREE.Scene();
        scene.background = new THREE.Color(0xffffff);
        scene.add(new THREE.Mesh(shell, new THREE.MeshPhysicalMaterial({
            transmission: 1, ior: 1, roughness: 0.04, vertexColors: true,
            side: cell === 1 ? THREE.FrontSide : THREE.DoubleSide,
        })));
        return scene;
    });
    const blockerShape = new THREE.PlaneGeometry(0.6, 1.6);
    const blocker = new THREE.Mesh(blockerShape, new THREE.MeshBasicMaterial({
        color: new THREE.Color().setRGB(0.5, 0.75, 1),
    }));
    blocker.position.x = 0.5;
    scenes[2].add(blocker);
    try {
        const capture = CaptureRasterStateRows(scenes);
        const offset = (24 * capture.width + 32) * 3;
        const rear = capture.pixels.slice(offset, offset + 3);
        // Check that this WebGL driver exercised the stock optional rear-surface path.
        if (rear.some((value, channel) => Math.abs(value - [64, 128, 191][channel]) > 1)) {
            throw new Error(`WebGL transmission did not capture the tinted rear surface: ${rear}`);
        }
        return capture;
    } finally {
        shell.dispose();
        blockerShape.dispose();
    }
}

/**
 * @brief Compare explicit facing, mirrored normals, instanced back faces and shadow-side overrides.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Eight RGB cells.
 */
function CaptureMaterialSides() {
    const panels = new THREE.BufferGeometry();
    panels.setIndex([0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6]);
    panels.setAttribute("position", new THREE.Float32BufferAttribute([
        -1.4, -0.6, 0, -0.3, -0.6, 0, -0.3, 0.6, 0, -1.4, 0.6, 0,
        0.3, -0.6, 0, 1.4, -0.6, 0, 1.4, 0.6, 0, 0.3, 0.6, 0,
    ], 3));
    panels.setAttribute("color", new THREE.Float32BufferAttribute([
        1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1,
    ], 3));
    panels.setAttribute("normal", new THREE.Float32BufferAttribute([
        0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1,
        -0.6, 0, -0.8, -0.6, 0, -0.8, -0.6, 0, -0.8, -0.6, 0, -0.8,
    ], 3));
    const colorMaterial = (side) => new THREE.MeshBasicMaterial({ side, vertexColors: true });
    const scenes = Array.from({ length: 8 }, () => new THREE.Scene());
    for (const [row, side] of [THREE.FrontSide, THREE.BackSide, THREE.DoubleSide].entries()) {
        scenes[row].add(new THREE.Mesh(panels, colorMaterial(side)));
    }
    const mirror = new THREE.Mesh(panels, colorMaterial(THREE.BackSide));
    mirror.scale.x = -1;
    scenes[3].add(mirror);
    scenes[4].add(new THREE.Mesh(panels, new THREE.MeshNormalMaterial({ side: THREE.BackSide })));
    const batch = new THREE.InstancedMesh(panels, colorMaterial(THREE.BackSide), 2);
    for (const [index, x] of [-0.72, 0.72].entries()) {
        batch.setMatrixAt(index, new THREE.Matrix4().makeScale(0.4, 0.4, 1).setPosition(x, 0, 0));
    }
    scenes[5].add(batch);
    const cardShape = new THREE.PlaneGeometry(1, 0.8);
    const receiverShape = new THREE.PlaneGeometry(3, 2.2);
    const lights = [];
    for (const [row, shadowSide] of [null, THREE.BackSide].entries()) {
        const scene = scenes[6 + row];
        scene.background = new THREE.Color(0xffffff);
        const light = new THREE.DirectionalLight();
        light.position.z = 4;
        light.castShadow = true;
        light.shadow.mapSize.set(128, 128);
        Object.assign(light.shadow.camera, {
            left: -1.6, right: 1.6, bottom: -1.6, top: 1.6, near: 0.5, far: 12,
        });
        light.shadow.camera.updateProjectionMatrix();
        lights.push(light);
        const card = new THREE.Mesh(cardShape,
            new THREE.MeshBasicMaterial({ side: THREE.BackSide, shadowSide }));
        card.castShadow = true;
        const receiver = new THREE.Mesh(receiverShape, new THREE.ShadowMaterial());
        receiver.position.z = -1;
        receiver.receiveShadow = true;
        scene.add(light, card, receiver);
    }
    try {
        return CaptureRasterStateRows(scenes, true);
    } finally {
        for (const light of lights) light.dispose();
        for (const shape of [panels, cardShape, receiverShape]) shape.dispose();
    }
}

/**
 * @brief Capture stock sprites with matched materials and frontal or oblique cameras.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Three linear RGB frames.
 */
function CaptureSprites() {
    const width = 128, height = 96;
    const scene = new THREE.Scene();
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    scene.fog = new THREE.Fog(rgb(0.12, 0.17, 0.25), 4, 10);
    const map = Texel([
        236, 74, 56, 255, 43, 216, 164, 132,
        61, 94, 232, 211, 236, 205, 75, 45,
    ], false, 2, 2);
    const alphaMap = Texel([255, 54, 0, 255, 0, 195, 255, 255], false, 2);
    for (const texture of [map, alphaMap]) {
        texture.flipY = true;
        texture.magFilter = THREE.NearestFilter;
        texture.minFilter = THREE.NearestFilter;
        texture.needsUpdate = true;
    }
    alphaMap.minFilter = THREE.NearestMipmapNearestFilter;
    alphaMap.generateMipmaps = true;
    alphaMap.offset.x = 0.13;

    const badge = new THREE.Sprite(new THREE.SpriteMaterial({
        map, alphaMap, alphaTest: 0.22, opacity: 0.84, rotation: 0.27,
    }));
    badge.position.set(-0.07, 0.03, -0.16);
    badge.scale.set(0.82, 0.92, 1);
    badge.rotation.y = 0.6;
    badge.center.set(0.17, 0.68);
    const group = new THREE.Group();
    group.position.set(-0.92, 0.45, 0.7);
    group.scale.set(1.4, 0.8, 0.9);
    group.rotation.y = 0.45;
    group.add(badge);
    scene.add(group);

    const addSprite = (color, position) => {
        const sprite = new THREE.Sprite(new THREE.SpriteMaterial({
            color: rgb(...color), opacity: 0.5, rotation: -0.16,
            sizeAttenuation: false, depthWrite: false, fog: false,
        }));
        sprite.position.set(...position);
        sprite.scale.set(0.23, 0.18, 1);
        scene.add(sprite);
        return sprite;
    };
    const distant = addSprite([0.21, 0.8, 0.96], [0.72, -0.39, -0.9]);
    const nearby = addSprite([0.87, 0.45, 0.13], [0.55, -0.36, 1.3]);
    const blocker = new THREE.Mesh(new THREE.PlaneGeometry(0.61, 0.37),
        new THREE.MeshBasicMaterial({ color: rgb(0.18, 0.26, 0.31) }));
    blocker.position.set(0.35, -0.42, 0.8);
    scene.add(blocker);
    const edge = new THREE.Sprite(new THREE.SpriteMaterial({ color: rgb(0.35, 0.83, 0.28) }));
    edge.position.set(2.03, 0.61, -0.3);
    edge.scale.set(0.55, 0.4, 1);
    edge.center.set(1, 0.5);
    scene.add(edge);

    const front = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.5, 20);
    const perspective = new THREE.PerspectiveCamera(48, width / height, 0.5, 20);
    const tilted = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.5, 20);
    front.position.set(0, 0, 6);
    perspective.position.set(0, 0, 6);
    tilted.position.set(4, 2, 5);
    const cameras = [front, perspective, tilted];
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    renderer.setClearColor(rgb(12 / 255, 20 / 255, 28 / 255), 1);
    const target = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * cameras.length * 3);
    try {
        for (const [row, camera] of cameras.entries()) {
            camera.lookAt(0, 0, 0);
            renderer.setRenderTarget(target);
            renderer.render(scene, camera);
            renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
            for (let y = 0; y < height; ++y) {
                for (let x = 0; x < width; ++x) {
                    const from = ((height - y - 1) * width + x) * 4;
                    pixels.set(rgba.subarray(from, from + 3), ((row * height + y) * width + x) * 3);
                }
            }
        }
        return { width, height: height * cameras.length, revision: THREE.REVISION,
            pixels: Array.from(pixels) };
    } finally {
        for (const sprite of [badge, distant, nearby, edge]) sprite.material.dispose();
        blocker.geometry.dispose();
        blocker.material.dispose();
        map.dispose();
        alphaMap.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture stock MeshDepthMaterial with all encodings and both camera models.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB and alpha cells.
 */
function CaptureMeshDepthMaterial() {
    const width = 48, height = 32, columns = 4, rows = 2;
    const packings = [
        THREE.BasicDepthPacking, THREE.RGDepthPacking, THREE.RGBDepthPacking, THREE.RGBADepthPacking,
    ];
    const depth = (52 + (93 + 171.25 / 256) / 256) / 256;
    const scene = new THREE.Scene();
    const geometry = new THREE.PlaneGeometry(0.9, 1.12);
    const front = new THREE.Mesh(geometry, new THREE.MeshDepthMaterial());
    // Bake the native fixture's half-weight Morph and joint placement independently.
    front.position.set(-0.75, 0, 3 - 8 * depth);
    const map = Texel([255, 255, 255, 0, 255, 255, 255, 255], false, 2);
    const alphaMap = Texel([255, 0, 255, 255, 255, 255, 255, 255], false, 2);
    const displacementMap = Texel([255, 0, 0, 255]);
    const rear = new THREE.Mesh(geometry, new THREE.MeshDepthMaterial({
        map, alphaMap, alphaTest: 0.5,
        displacementMap, displacementScale: 0.25, displacementBias: -0.125,
    }));
    rear.position.set(0.75, 0, 0.625);
    scene.add(front, rear);
    const cameras = [
        new THREE.OrthographicCamera(-1.5, 1.5, 1, -1, 1, 9),
        new THREE.PerspectiveCamera(60, width / height, 1, 9),
    ];
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    renderer.setClearColor(0x000000, 0);
    const target = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const colorSize = width * columns * height * rows * 3;
    const pixels = new Uint8Array(colorSize * 2);
    try {
        for (const [row, camera] of cameras.entries()) {
            camera.position.set(0, 0, 4);
            camera.lookAt(0, 0, 0);
            for (const [column, packing] of packings.entries()) {
                for (const mesh of [front, rear]) {
                    mesh.material.depthPacking = packing;
                    mesh.material.needsUpdate = true;
                }
                renderer.setRenderTarget(target);
                renderer.render(scene, camera);
                renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
                if (row === 0 && packing === THREE.RGBADepthPacking) {
                    // The red depth byte survives even when a covered pixel stores zero alpha.
                    const at = x => rgba.subarray(((height - 17) * width + x) * 4,
                        ((height - 17) * width + x) * 4 + 4);
                    const left = at(12), right = at(40);
                    // Stock WebGL rounds once at the signed clip coordinate before remapping it.
                    const projected = Math.fround(Math.fround(2 * depth - 1) * 0.5 + 0.5);
                    const lowByte = Math.round((projected * 16777216 % 1) * 255);
                    if (left[0] !== 52 || Math.abs(left[3] - lowByte) > 1 ||
                        right[0] !== 72 || right[3] !== 0 || at(32).some(value => value !== 0)) {
                        throw new Error(`Stock packed depth returned unexpected RGBA: ${left}, ${right}`);
                    }
                }
                for (let y = 0; y < height; ++y) {
                    for (let x = 0; x < width; ++x) {
                        const source = ((height - y - 1) * width + x) * 4;
                        const destination = (((row * height + y) * columns + column) * width + x) * 3;
                        pixels.set(rgba.subarray(source, source + 3), destination);
                        pixels.fill(rgba[source + 3], colorSize + destination, colorSize + destination + 3);
                    }
                }
            }
        }
        return { width: width * columns, height: 2 * height * rows, revision: THREE.REVISION,
            pixels: Array.from(pixels) };
    } finally {
        for (const texture of [map, alphaMap, displacementMap]) texture.dispose();
        for (const mesh of [front, rear]) mesh.material.dispose();
        geometry.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render stock ShadowMaterial over transparent black with two shadow maps.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Linear premultiplied RGB.
 */
function CaptureShadowMaterial() {
    const width = 128, height = 96;
    const scene = new THREE.Scene();
    const camera = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 5.5, 10);
    camera.position.set(0, 0, 6);
    camera.lookAt(0, 0, 0);
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.LinearSRGBColorSpace);
    const receiver = new THREE.Mesh(new THREE.PlaneGeometry(4, 3),
        new THREE.ShadowMaterial({ color: rgb(0.75, 0.375, 0.125), opacity: 0.8 }));
    receiver.receiveShadow = true;
    const caster = new THREE.Mesh(new THREE.BoxGeometry(1.6, 1.1, 0.2),
        new THREE.MeshBasicMaterial());
    caster.position.z = 1.2;
    caster.castShadow = true;
    scene.add(caster, receiver);
    // The left light supplies a shadow with zero direct irradiance.
    const lights = [[3, 0.5, 0], [-3, 0.75, 3]].map(([x, strength, energy]) => {
        const light = new THREE.DirectionalLight(rgb(0.1, 0.9, 0.5), energy);
        light.position.set(x, 0, 6);
        light.castShadow = true;
        light.shadow.mapSize.set(256, 256);
        light.shadow.intensity = strength;
        Object.assign(light.shadow.camera, {
            left: -2.5, right: 2.5, top: 2.5, bottom: -2.5, near: 0.5, far: 16,
        });
        light.shadow.camera.updateProjectionMatrix();
        scene.add(light, light.target);
        return light;
    });

    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: true });
    renderer.shadowMap.enabled = true;
    renderer.shadowMap.type = THREE.BasicShadowMap;
    renderer.setClearColor(0x000000, 0);
    const target = new THREE.WebGLRenderTarget(width, height);
    try {
        renderer.setRenderTarget(target);
        renderer.render(scene, camera);
        const rgba = new Uint8Array(width * height * 4);
        renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
        const pixels = new Uint8Array(width * height * 3);
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const from = ((height - y - 1) * width + x) * 4;
                pixels.set(rgba.subarray(from, from + 3), (y * width + x) * 3);
            }
        }
        // A broken browser shadow or alpha setup should fail before comparing renderers.
        const alpha = [8, 32, 64, 96].map(x => rgba[((height - 49) * width + x) * 4 + 3]);
        if (alpha.some((value, index) => Math.abs(value - [0, 102, 179, 153][index]) > 1)) {
            throw new Error(`Stock ShadowMaterial returned unexpected alpha: ${alpha}`);
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const light of lights) light.dispose();
        for (const mesh of [caster, receiver]) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Draw stock mesh wireframes with shared indices, blending, and native instancing.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Linear pixels.
 */
function CaptureMeshWireframe() {
    const width = 160, height = 120;
    const scene = new THREE.Scene();
    const camera = new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.1, 12);
    camera.position.set(0, 0, 4);
    camera.lookAt(0, 0, 0);
    const rgb = (r, g, b) => new THREE.Color().setRGB(r, g, b);
    const shared = new THREE.BufferGeometry();
    shared.setAttribute("position", new THREE.Float32BufferAttribute([
        -0.51, -0.37, 0, 0.52, -0.37, 0, 0.52, 0.38, 0, -0.51, 0.38, 0
    ], 3));
    shared.setAttribute("normal", new THREE.Float32BufferAttribute([
        0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1
    ], 3));
    shared.setIndex([0, 1, 2, 0, 2, 3]);
    const wire = new THREE.Mesh(shared,
        new THREE.MeshBasicMaterial({ color: rgb(0.82, 0.33, 0.19), wireframe: true,
            transparent: true, opacity: 0.6, depthWrite: false }));
    wire.position.set(-0.88, 0.66, 0);
    const solid = new THREE.Mesh(shared, new THREE.MeshBasicMaterial({ color: rgb(0.13, 0.29, 0.54) }));
    solid.position.set(0.84, -0.57, 0);
    const instances = new THREE.InstancedMesh(shared,
        new THREE.MeshLambertMaterial({ color: rgb(0.21, 0.75, 0.53), wireframe: true, flatShading: true }), 2);
    for (const [index, x] of [0.45, 1.19].entries()) {
        instances.setMatrixAt(index, new THREE.Matrix4().makeScale(0.6, 0.6, 1).setPosition(x, 0.7, 0));
    }
    instances.setColorAt(1, rgb(0.75, 0.6, 1));
    const sun = new THREE.DirectionalLight(0xffffff, Math.PI);
    sun.position.set(0, 0, 4);
    // Match the independently evaluated half-weight Morph followed by joint translation.
    const posed = new THREE.BufferGeometry();
    posed.setAttribute("position", new THREE.Float32BufferAttribute([
        -0.46, -0.27, 0, 0.38, -0.29, 0, 0.07, 0.41, 0
    ], 3));
    const deformed = new THREE.Mesh(posed, new THREE.MeshBasicMaterial({
        color: rgb(0.64, 0.35, 0.87), wireframe: true
    }));
    deformed.position.set(-0.83, -0.61, 0);
    scene.add(wire, solid, instances, sun, deformed);

    const renderer = new THREE.WebGLRenderer({ antialias: false });
    renderer.setClearColor(rgb(12 / 255, 20 / 255, 28 / 255), 1);
    const target = new THREE.WebGLRenderTarget(width, height);
    try {
        renderer.setRenderTarget(target);
        renderer.render(scene, camera);
        const rgba = new Uint8Array(width * height * 4);
        renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
        const pixels = new Uint8Array(width * height * 3);
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const from = ((height - y - 1) * width + x) * 4;
                pixels.set(rgba.subarray(from, from + 3), (y * width + x) * 3);
            }
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        shared.dispose();
        posed.dispose();
        for (const mesh of [wire, solid, instances, deformed]) mesh.material.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Draw unequal tiles through stock r187 camera offsets and reassemble their pixels.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Camera grids.
 */
function CaptureCameraViewOffset() {
    const width = 112, height = 144;
    const tiles = [[0, 0, 63, 57], [63, 0, 49, 57], [0, 57, 63, 87], [63, 57, 49, 87]];
    const scene = new THREE.Scene();
    const add = (size, position, color) => {
        const mesh = new THREE.Mesh(new THREE.PlaneGeometry(...size),
            new THREE.MeshBasicMaterial({ color: new THREE.Color().setRGB(...color) }));
        mesh.position.set(...position);
        scene.add(mesh);
    };
    add([1.45, 1.96], [-0.82, 0.65, 0.35], [0.92, 0.23, 0.14]);
    add([1.82, 1.32], [0.63, 0.58, 0.19], [0.12, 0.72, 0.36]);
    add([0.89, 1.84], [0.01, -0.61, 0.72], [0.88, 0.67, 0.18]);
    add([2.76, 0.57], [-0.17, -1.13, -0.48], [0.22, 0.44, 0.83]);
    add([2.16, 1.73], [0.17, 0.23, -0.92], [0.49, 0.29, 0.76]);

    const perspective = new THREE.PerspectiveCamera(55, width / height, 0.1, 12);
    perspective.filmGauge = 32;
    perspective.filmOffset = 2.5;
    perspective.setFocalLength(28);
    const cameras = [perspective, new THREE.OrthographicCamera(-2.25, 1.6, 2.7, -2.3, 0.1, 12)];
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    renderer.setClearColor(new THREE.Color().setRGB(16 / 255, 24 / 255, 32 / 255), 1);
    const target = new THREE.WebGLRenderTarget(width, height);
    const pixels = new Uint8Array(width * height * cameras.length * 3);
    try {
        for (const [row, camera] of cameras.entries()) {
            camera.position.set(0.2, 0.12, 4.5);
            camera.lookAt(0, 0, 0);
            camera.zoom = 1.15;
            for (const [x, y, w, h] of tiles) {
                camera.setViewOffset(width, height, x, y, w, h);
                target.setSize(w, h);
                renderer.setRenderTarget(target);
                renderer.render(scene, camera);
                const rgba = new Uint8Array(w * h * 4);
                renderer.readRenderTargetPixels(target, 0, 0, w, h, rgba);
                for (let line = 0; line < h; ++line) {
                    for (let column = 0; column < w; ++column) {
                        const source = ((h - line - 1) * w + column) * 4;
                        const dest = ((row * height + y + line) * width + x + column) * 3;
                        pixels.set(rgba.subarray(source, source + 3), dest);
                    }
                }
            }
        }
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading a Three.js camera tile failed");
        }
        return { width, height: height * cameras.length, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const mesh of scene.children) {
            mesh.geometry.dispose();
            mesh.material.dispose();
        }
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Capture stock world-space clipping with two camera projections and large points.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} The vertically stacked RGB frames.
 */
function CaptureClippingPlanes() {
    const scene = new THREE.Scene();
    const geometry = new THREE.PlaneGeometry(2.8, 1.9);
    const front = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ color: 0xff0000 }));
    front.position.z = 0.62;
    const back = new THREE.Mesh(geometry, new THREE.MeshStandardMaterial({ color: 0, emissive: 0x00ff00 }));
    back.position.z = -0.55;
    const points = new THREE.BufferGeometry();
    points.setAttribute("position", new THREE.Float32BufferAttribute([0.43, 0.61, 0.63, 0.30, 0.68, 0.63], 3));
    scene.add(front, back, new THREE.Points(points, new THREE.PointsMaterial({
        color: 0xff00ff, size: 16, sizeAttenuation: false,
    })));
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    renderer.clippingPlanes = [
        new THREE.Plane(new THREE.Vector3(1, 0.19, -0.8), -0.014).normalize(),
        new THREE.Plane(new THREE.Vector3(-0.07, 1, 0.11), 0.351).normalize(),
    ];
    return CaptureClippingCameras(scene, renderer, [null], () => {});
}

/**
 * @brief Capture stock clipping with local planes disabled and both rules enabled.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} The vertically stacked RGB frames.
 */
function CaptureMaterialClipping() {
    const scene = new THREE.Scene();
    const material = new THREE.MeshStandardMaterial({
        color: 0,
        emissive: 0xff0000,
        clippingPlanes: [
            new THREE.Plane(new THREE.Vector3(1, 0.12, -0.1), -0.0537).normalize(),
            new THREE.Plane(new THREE.Vector3(0.09, 1, 0.1), -0.065).normalize(),
        ],
    });
    const front = new THREE.Mesh(new THREE.PlaneGeometry(2.83, 1.91), material);
    front.position.z = 0.61;
    const back = new THREE.Mesh(new THREE.PlaneGeometry(3.7, 2.75),
        new THREE.MeshBasicMaterial({ color: 0x0000ff }));
    back.position.z = -0.43;
    scene.add(front, back);
    const renderer = new THREE.WebGLRenderer({ antialias: false });
    renderer.clippingPlanes = [new THREE.Plane(new THREE.Vector3(1, 0, 0), 0.97)];
    return CaptureClippingCameras(scene, renderer, [0, 1, 2], mode => {
        renderer.localClippingEnabled = mode !== 0;
        material.clipIntersection = mode === 2;
    });
}

/**
 * @brief Read each configuration in both projections while retaining one renderer.
 * @param {THREE.Scene} scene Fixture meshes and points.
 * @param {THREE.WebGLRenderer} renderer Reference renderer with its global planes.
 * @param {Array} modes Per-camera settings packed into consecutive rows.
 * @param {Function} configure Apply one reference mode before drawing.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} Linear RGB atlas.
 */
function CaptureClippingCameras(scene, renderer, modes, configure) {
    const width = 128, height = 96;
    const cameras = [
        new THREE.PerspectiveCamera(34, width / height, 0.1, 12),
        new THREE.OrthographicCamera(-1.6, 1.6, 1.2, -1.2, 0.1, 12),
    ];
    const target = new THREE.WebGLRenderTarget(width, height);
    const rgba = new Uint8Array(width * height * 4);
    const rows = cameras.length * modes.length;
    const pixels = new Uint8Array(width * height * rows * 3);
    try {
        renderer.setRenderTarget(target);
        let row = 0;
        for (const camera of cameras) {
            camera.position.z = 4;
            for (const mode of modes) {
                configure(mode);
                renderer.render(scene, camera);
                renderer.readRenderTargetPixels(target, 0, 0, width, height, rgba);
                for (let y = 0; y < height; ++y) {
                    for (let x = 0; x < width; ++x) {
                        const source = ((height - y - 1) * width + x) * 4;
                        const dest = ((row * height + y) * width + x) * 3;
                        pixels.set(rgba.subarray(source, source + 3), dest);
                    }
                }
                ++row;
            }
        }
        return { width, height: height * rows, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        for (const object of scene.children) object.material.dispose();
        for (const geometry of new Set(scene.children.map(object => object.geometry))) geometry.dispose();
        target.dispose();
        renderer.dispose();
    }
}

/**
 * @brief Render a controlled fixture on the pinned reference backend.
 * @param {string} fixture Select the fixture to capture.
 * @param {object} sharedPostInput Optional input image for pixel-exact fullscreen comparisons.
 * @param {boolean} saoPixelCenter Match the SAO phase input to the exact fragment center.
 * @param {boolean} gtaoStockDenoise Use seeded Three.js filter noise for GTAO.
 * @param {boolean} ssrStockDepth Use the reference SSR's default depth precision.
 * @return {{width: number, height: number, revision: string, pixels: number[]}} RGB capture.
 */
function Capture(fixture, sharedPostInput, saoPixelCenter, gtaoStockDenoise, ssrStockDepth) {
    if (fixture === "punctual-decay") {
        return CapturePunctualDecay();
    }
    if (THREE.REVISION !== "187") {
        throw new Error("Expected Three.js r187, got r" + THREE.REVISION);
    }
    if (fixture === "tone-mapping") {
        return CaptureToneMapping();
    }
    if (fixture === "afterimage") {
        return CaptureAfterimage();
    }
    if (fixture === "glitch") {
        return CaptureGlitch();
    }
    if (fixture === "transition") {
        return CaptureTransition();
    }
    if (fixture === "mask") {
        return CaptureMask();
    }
    if (fixture === "save-pass") {
        return CaptureSavePass();
    }
    if (fixture === "ssao" || fixture === "sao" || fixture === "gtao") {
        return CaptureOcclusion(fixture, saoPixelCenter, gtaoStockDenoise);
    }
    if (fixture === "ssr") {
        return CaptureSsr(ssrStockDepth);
    }
    if (fixture === "planar-reflection") {
        return CapturePlanarReflection();
    }
    if (fixture === "depth-mirror") {
        return CaptureDepthMirror();
    }
    if (fixture === "shader-pass") {
        return CaptureCustomShaderPass();
    }
    if (fixture === "bokeh" || fixture === "bokeh-ortho") {
        return CaptureBokeh(fixture === "bokeh-ortho");
    }
    if (fixture === "smaa") {
        return CaptureSmaa(sharedPostInput);
    }
    if (fixture === "lut") {
        return CaptureColorLut();
    }
    if (fixture === "texture-overlay") {
        return CaptureTextureOverlay();
    }
    if (fixture === "cube-texture") {
        return CaptureCubeTexture();
    }
    if (fixture === "render-pixelated") {
        return CaptureRenderPixelated();
    }
    if (fixture === "outline") {
        return CaptureOutline();
    }
    if (fixture === "halftone" || fixture === "halftone-flat") {
        return CaptureHalftone(fixture === "halftone-flat");
    }
    if (fixture === "lod-layers") {
        return CaptureLodLayers();
    }
    if (fixture === "camera-view-offset") {
        return CaptureCameraViewOffset();
    }
    if (fixture === "clipping-planes") {
        return CaptureClippingPlanes();
    }
    if (fixture === "material-clipping") {
        return CaptureMaterialClipping();
    }
    if (fixture === "points") {
        return CapturePoints();
    }
    if (fixture === "wide-lines") {
        return CaptureWideLines();
    }
    if (fixture === "wireframe") {
        return CaptureMeshWireframe();
    }
    if (fixture === "shadow-material") {
        return CaptureShadowMaterial();
    }
    if (fixture === "sprites") {
        return CaptureSprites();
    }
    if (fixture === "render-order") {
        return CaptureRenderOrder();
    }
    if (fixture === "material-blending") {
        return CaptureMaterialBlending();
    }
    if (fixture === "custom-blending") {
        return CaptureCustomBlending();
    }
    if (fixture === "depth-controls") {
        return CaptureDepthControls();
    }
    if (fixture === "depth-functions") {
        return CaptureDepthFunctions();
    }
    if (fixture === "color-write") {
        return CaptureColorWrite();
    }
    if (fixture === "polygon-offset") {
        return CapturePolygonOffset();
    }
    if (fixture === "transparent-faces") {
        return CaptureTransparentFaces();
    }
    if (fixture === "transmission-backfaces") {
        return CaptureTransmissionBackfaces();
    }
    if (fixture === "material-sides") {
        return CaptureMaterialSides();
    }
    if (fixture === "depth-material") {
        return CaptureMeshDepthMaterial();
    }
    if (fixture === "wide-lines-aa") {
        return CaptureWideLineAntialias();
    }
    if (fixture === "msaa") {
        return CaptureSceneMsaa();
    }
    if (fixture === "draw-range") {
        return CaptureDrawRange();
    }
    if (fixture === "alpha-hash") {
        return CaptureAlphaHash();
    }
    if (fixture === "basic-maps") {
        return CaptureBasicMaps();
    }
    if (fixture === "scene-override") {
        return CaptureSceneMaterialOverride();
    }
    if (fixture === "material-groups") {
        return CaptureMaterialGroups();
    }
    if (fixture === "morph-colors") {
        return CaptureMorphColors();
    }
    if (fixture === "instance-morphs") {
        return CaptureInstanceMorphs();
    }
    if (fixture === "alpha-to-coverage") {
        return CaptureAlphaToCoverage();
    }
    if (fixture === "ssaa") {
        return CaptureSceneSsaa();
    }
    if (fixture === "taa") {
        return CaptureSceneTaa();
    }
    if (fixture === "unreal-bloom" || fixture === "unreal-bloom-wide") {
        return CaptureUnrealBloom(fixture === "unreal-bloom-wide");
    }

    const width = 320;
    const height = 240;
    const renderer = new THREE.WebGLRenderer({ antialias: false, alpha: false });
    // Use identical linear render targets and disable tone mapping for both fixture families.
    renderer.toneMapping = THREE.NoToneMapping;
    const matcap = fixture === "matcap" || fixture === "matcap-ortho";
    const clear = matcap ? [16 / 255, 24 / 255, 32 / 255] : [0.035, 0.055, 0.08];
    renderer.setClearColor(new THREE.Color().setRGB(...clear), 1);
    const samples = fixture === "frosted-msaa" ? 4 : 0;
    const output = new THREE.WebGLRenderTarget(width, height, { samples });
    const scene = new THREE.Scene();
    const camera = fixture === "fog-exp2"
        ? new THREE.OrthographicCamera(-3.15, 3.15, 2.3625, -2.3625, 0.1, 50)
        : fixture === "matcap-ortho" ? new THREE.OrthographicCamera(-2, 2, 1.5, -1.5, 0.1, 50)
        : new THREE.PerspectiveCamera(
            matcap || ["lit", "lambert", "toon", "classic-environment", "basic-environment", "hemisphere", "light-probe", "fog-linear"].includes(fixture)
                ? 43 : 48,
            width / height, 0.1, 50);
    if (fixture === "lit") {
        PopulateLitScene(scene, camera);
    } else if (matcap) {
        PopulateMatcap(scene, camera);
    } else if (fixture === "toon") {
        PopulateToon(scene, camera);
    } else if (fixture === "lambert") {
        PopulateLambertScene(scene, camera);
    } else if (fixture === "classic-environment" || fixture === "basic-environment") {
        PopulateClassicEnvironment(scene, camera, fixture === "basic-environment");
    } else if (fixture === "hemisphere") {
        PopulateHemisphereLighting(scene, camera);
    } else if (fixture === "light-probe") {
        PopulateLightProbe(scene, camera);
    } else if (fixture === "fog-linear" || fixture === "fog-exp2") {
        PopulateFog(scene, camera, fixture === "fog-exp2");
    } else if (fixture === "frosted" || fixture === "frosted-msaa") {
        PopulateFrostedGlassScene(scene, camera);
    } else {
        PopulateUnlitScene(scene, camera, fixture === "srgb");
    }

    const rgba = new Uint8Array(width * height * 4);
    const pixels = new Uint8Array(width * height * 3);
    try {
        if (fixture === "fxaa" || fixture === "fxaa-input") {
            RenderFxaa(renderer, output, fixture === "fxaa", sharedPostInput);
        } else if (fixture === "hdr-output") {
            RenderHdrOutput(renderer, output);
        } else {
            renderer.setRenderTarget(output);
            renderer.render(scene, camera);
        }
        renderer.readRenderTargetPixels(output, 0, 0, width, height, rgba);
        if (renderer.getContext().getError() !== 0) {
            throw new Error("Reading the Three.js WebGL render target failed");
        }
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const source = ((height - y - 1) * width + x) * 4;
                const destination = (y * width + x) * 3;
                pixels.set(rgba.subarray(source, source + 3), destination);
            }
        }
        return { width, height, revision: THREE.REVISION, pixels: Array.from(pixels) };
    } finally {
        output.dispose();
        renderer.dispose();
    }
}

window.CaptureThreeReference = Capture;
