/**
 * @file three-scene-capture.mjs
 * @brief Capture one real scene submission for cross-backend diagnostic replay.
 */

import { ProfileCompletedFrames } from "./three-frame-completion.mjs";
import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { CaptureCssLayers, CaptureOverlay } from "./three-scene-overlays.mjs";
import { InstallBlockDecoder } from "./three-block-texture.mjs";
import { InstallAttributeReplay } from "./three-attribute-replay.mjs";
import { InstallScatteringReplay } from "./three-scattering-replay.mjs";
import { InstallSpotReplay } from "./three-spot-replay.mjs";
import { InstallProbeReplay } from "./three-probe-replay.mjs";

/**
 * @brief Observe Three's public developer events without modifying the example sources.
 * @details Retain a submitted scene rather than guessing the camera from the scene tree.
 * The original page screenshot is recorded before the separate diagnostic submission.
 */
export function ObserveScenes() {
    const events = new EventTarget();
    Object.defineProperty(window, "__THREE_DEVTOOLS__", { value: events });
    const frames = new Map();
    Object.defineProperty(window, "__nerionFrames", { value: frames });
    /*
     * Some examples discard CPU buffers on the first upload. Retain the
     * typed array by attribute identity, without overriding disposal callbacks.
     */
    const uploaded = new WeakMap();
    Object.defineProperty(window, "__nerionUploaded", { value: uploaded });
    /*
     * r187 reuses a scratch cube between PMREM conversions. Resolve each
     * convolution to its original asset immediately, before the next upload
     * replaces the scratch binding. Never read back a filtered render target.
     */
    const radiance = new WeakMap();
    Object.defineProperty(window, "__nerionRadiance", { value: radiance });
    const colors = new WeakMap();
    const histories = new WeakMap();
    Object.defineProperty(window, "__nerionHistories", { value: histories });
    const arrayWrites = new WeakMap();
    Object.defineProperty(window, "__nerionArrayWrites", { value: arrayWrites });
    Object.defineProperty(window, "__nerionKtx", { value: new WeakMap() });
    Object.defineProperty(window, "__nerionWebp", { value: new WeakMap() });
    events.addEventListener("observe", ({ detail: scene }) => {
        if (scene?.isWebGPURenderer || scene?.isWebGLRenderer) {
            const render = scene.render;
            scene.render = function (root, camera, ...rest) {
                const target = this.getRenderTarget();
                const result = render.call(this, root, camera, ...rest);
                /*
                 * Track the last scalar copy by destination layer. Keep the
                 * input and gain, never a readback of the rendered attachment.
                 */
                /*
                 * Remember the producer of a postprocess input. The following
                 * depth-only override must not replace the color submission.
                 */
                if (target?.texture && root?.isScene && !root.overrideMaterial) {
                    colors.set(target.texture, { root, camera, target });
                    /*
                     * Follow ping-pong history by texture identity. Retain the
                     * light inputs before animation updates their transforms.
                     */
                    const draw = root.children.find(o => o.material?.uniforms?.averagingWindow);
                    const state = draw?.material.uniforms;
                    if (state?.previousShadowMap) {
                        const lights = [];
                        for (const light of root.children) {
                            if (!light.isDirectionalLight || !light.visible) continue;
                            const targetPosition = light.position.clone().setFromMatrixPosition(light.target.matrixWorld);
                            const direction = light.position.clone().setFromMatrixPosition(light.matrixWorld)
                                .sub(targetPosition).normalize();
                            lights.push({ direction: direction.toArray(),
                                energy: light.color.clone().multiplyScalar(light.intensity).toArray(),
                                resolution: light.castShadow ? light.shadow.mapSize.x : 0,
                                transform: light.shadow.matrix.toArray() });
                        }
                        const prior = histories.get(state.previousShadowMap.value) ?? [];
                        const history = prior.slice(-63);
                        history.push({ lights, weight: 1 / state.averagingWindow.value });
                        histories.set(target.texture, history);
                    }
                }
                /*
                 * A fullscreen triangle can be submitted directly, without a
                 * Scene. Preserve the input producer and the actual final pass.
                 */
                const uniforms = !target && root?.isMesh && root.material?.uniforms;
                const source = colors.get(uniforms?.tDiffuse?.value);
                if (source && uniforms.rotateR && uniforms.rotateG && uniforms.rotateB &&
                    uniforms.blendingMode && uniforms.radius) {
                    frames.set(source.root, { renderer: this, camera: source.camera, target: null,
                        direct: true, pattern: { ...source, output: root, eye: camera, uniforms } });
                }
                if (target?.texture?.isDataArrayTexture) {
                    const layer = this.getActiveCubeFace();
                    const material = root.children?.length === 1 ? root.children[0].material : null;
                    const uniforms = material?.uniforms;
                    const input = uniforms?.uTexture?.value;
                    const writes = arrayWrites.get(target.texture) ?? new Map();
                    writes.delete(layer);
                    if (input?.isDataArrayTexture && uniforms.uDepth && uniforms.uIntensity &&
                        input.format === 1028 && target.texture.format === 1028 &&
                        input.image.width === target.width && input.image.height === target.height &&
                        material.fragmentShader?.includes("voxel * uIntensity")) {
                        writes.set(layer, { input, slice: Math.trunc(uniforms.uDepth.value),
                            gain: uniforms.uIntensity.value });
                    }
                    arrayWrites.set(target.texture, writes);
                }
                if (target?.texture?.isCubeTexture) {
                    const output = target.texture;
                    const shader = root?.material;
                    const input = shader?.uniforms?.envMap?.value;
                    radiance.delete(output);
                    if (input && shader.name?.startsWith("PMREM")) {
                        const original = input.isRenderTargetTexture ? radiance.get(input) : input;
                        if (original) radiance.set(output, original);
                    } else if (root?.isScene && !root.children.length && root.background?.isColor) {
                        /*
                         * An empty, uniformly illuminated probe has constant
                         * linear radiance in all directions, including the poles.
                         */
                        radiance.set(output, root.background.clone());
                    }
                }
                if (root?.isScene && camera?.isCamera && !target &&
                    (frames.has(root) || frames.size < 32)) {
                    /*
                     * Some disposal tests unlink their only mesh immediately after
                     * render(). Retain at most one child until the next submission.
                     */
                    const single = root.children.length === 1 ? root.children[0] : null;
                    const scissor = this.getScissorTest?.() ? this.getScissor({
                        copy(v) { return { x: v.x, y: v.y, z: v.z, w: v.w }; },
                    }) : null;
                    /*
                     * StereoEffect submits adjacent half-width scissors. Keep
                     * their cameras together until the matching frame is frozen.
                     */
                    const left = frames.get(root);
                    const stereo = scissor && scissor.x === scissor.z && !scissor.y &&
                        left?.scissor?.x === 0 && !left.scissor.y && left.scissor.z === scissor.z &&
                        left.scissor.w === scissor.w && left.renderer === this &&
                        left.camera.layers.isEnabled(1) && camera.layers.isEnabled(2) &&
                        left.camera !== camera && left.camera.isPerspectiveCamera && camera.isPerspectiveCamera
                        ? [left.camera, camera] : null;
                    const quad = root.children.find(child => child.material?.uniforms?.tDepth);
                    const lens = quad?.material.uniforms;
                    const input = lens?.tDepth?.value && lens.focalDepth && lens.fstop &&
                        colors.get(lens.tColor?.value);
                    const bokeh = input && input.root !== root ? { ...input, lens,
                        rings: quad.material.defines?.RINGS, output: root, eye: camera } : null;
                    frames.set(root, { renderer: this, camera, target: null, direct: true,
                        single, scissor, stereo, bokeh });
                }
                return result;
            };
        }
        if (!scene?.isScene) return;
        const before = scene.onBeforeRender;
        scene.onBeforeRender = function (...parameters) {
            const result = before.apply(this, parameters);
            scene.traverseVisible(node => {
                const geometry = node.geometry;
                if (!geometry?.attributes) return;
                for (const key of ["position", "normal", "uv", "color", "index"]) {
                    const attribute = key === "index" ? geometry.index : geometry.attributes[key];
                    if (attribute?.array && Object.hasOwn(attribute, "onUploadCallback")) {
                        uploaded.set(attribute, attribute.array);
                    }
                }
            });
            return result;
        };
        const original = scene.onAfterRender;
        scene.onAfterRender = function (renderer, root, camera, target, ...rest) {
            const result = original.call(this, renderer, root, camera, target, ...rest);
            if (root === scene && camera?.isCamera && renderer?.domElement &&
                (frames.has(scene) || frames.size < 32)) {
                const prior = frames.get(scene);
                if (!prior?.direct && (!target || !prior || prior.target)) {
                    frames.set(scene, { renderer, camera, target });
                }
            }
            return result;
        };
    });
}

/**
 * @brief Serialize independent geometry, material and placement tables in little-endian order.
 * @details Runs synchronously in the page so no animation tick separates the source frame
 * from its transforms. The reference PNG never enters the native command stream.
 */
async function CaptureScene(profile = false) {
    const reasons = new Set();
    const candidates = [];
    let room = false;
    for (const [submitted, { renderer, camera, target, direct, single, svg }] of window.__nerionFrames) {
        const detached = !submitted.children.length && single?.geometry && !single.parent;
        const scene = detached ? Object.assign(Object.create(submitted), { children: [single] }) : submitted;
        if (detached) reasons.add("transient draw restored");
        if (scene.name === "RoomEnvironment") room = true;
        if (!camera.isOrthographicCamera && !camera.isPerspectiveCamera) continue;
        // PMREM cubemap cameras have a negative vertical FOV. They render the light
        // source, not the scene seen by the example visitor.
        if (camera.isPerspectiveCamera && camera.fov <= 0) continue;
        let count = 0;
        scene.traverseVisible(node => {
            if (node.geometry?.attributes?.position && node.layers.test(camera.layers)) ++count;
        });
        const sky = scene.background?.isTexture ? scene.background : scene.backgroundNode?.value;
        if (count > 0 || (sky?.isTexture && sky.image?.height && sky.image.width === 2 * sky.image.height)) {
            candidates.push({ scene, renderer, camera, count, target, direct, svg });
        }
    }
    const overlay = window.__nerionOverlay;
    if (overlay) {
        candidates.splice(0, candidates.length, overlay);
        for (const reason of overlay.reasons) reasons.add(reason);
    }
    if (!candidates.length) return { error: "No observed 3D scene with CPU-readable positions" };
    candidates.sort((a, b) => Number(!!b.direct) - Number(!!a.direct) ||
        Number(!!a.target) - Number(!!b.target) || b.count - a.count);
    const { renderer, target, svg } = candidates[0];
    const pattern = window.__nerionFrames.get(candidates[0].scene)?.pattern;
    const bokeh = window.__nerionFrames.get(candidates[0].scene)?.bokeh;
    const scene = bokeh?.root ?? candidates[0].scene;
    const camera = bokeh?.camera ?? candidates[0].camera;
    const canvas = svg || overlay?.css ? document.createElement("canvas") : renderer.domElement;
    if (overlay?.css) {
        canvas.width = innerWidth;
        canvas.height = innerHeight;
    }
    if (svg) {
        canvas.width = renderer.domElement.width.baseVal.value;
        canvas.height = renderer.domElement.height.baseVal.value;
        reasons.add("SVG paths rasterized by the browser");
    }
    if (!canvas.toDataURL || !canvas.width || !canvas.height || canvas.width * canvas.height > 4194304) {
        return { error: "No bounded readable drawing surface" };
    }
    if (target || renderer.getRenderTarget?.()) reasons.add("offscreen pipeline");
    if (candidates.length > 1) reasons.add("multiple scene submissions");
    if (camera.view?.enabled) reasons.add("multi-viewport camera");
    if (scene.environmentNode || scene.backgroundNode) reasons.add("environment graph");
    if (renderer.shadowMap?.enabled) reasons.add("native shadow filtering");
    if (renderer.autoClear === false || renderer.getScissorTest?.()) reasons.add("accumulation or scissor");
    const stereo = window.__nerionFrames.get(scene)?.stereo;
    const previous = renderer.getRenderTarget?.();
    /*
     * Lensflare owns its elements in a closure. Record their actual submitted
     * uniforms after screen culling, before the next quad reuses the material.
     */
    const elements = [];
    const direct = renderer.renderBufferDirect;
    if (direct) renderer.renderBufferDirect = function (eye, root, geometry, material, ...args) {
        if (eye === camera && !this.getRenderTarget() && material.name === "LensflareElementShader") {
            const uniforms = material.uniforms;
            elements.push({ map: uniforms.map.value, color: uniforms.color.value.clone(),
                center: uniforms.screenPosition.value.clone(), scale: uniforms.scale.value.clone() });
        }
        return direct.call(this, eye, root, geometry, material, ...args);
    };
    let png;
    try {
        if (previous) renderer.setRenderTarget(null);
        if (overlay) {
            png = overlay.css ? "css" : overlay.png;
        } else if (svg) {
            /*
             * Freeze the vector document now. Rasterize only after serialization,
             * so no animation tick separates geometry and reference transforms.
             */
            png = new XMLSerializer().serializeToString(renderer.domElement);
        } else {
            if (pattern) {
                renderer.setRenderTarget(pattern.target);
                renderer.clear();
                renderer.render(scene, camera);
                renderer.setRenderTarget(null);
                renderer.render(pattern.output, pattern.eye);
            } else if (bokeh) {
                renderer.render(bokeh.output, bokeh.eye);
            } else if (stereo) {
                /*
                 * Replaying only the final eye clears the other half. Restore
                 * both logical viewports, including the caller's scissor state.
                 */
                const copy = { copy: v => v.clone() };
                const viewport = renderer.getViewport(copy), scissor = renderer.getScissor(copy);
                const test = renderer.getScissorTest(), half = canvas.width / (2 * renderer.getPixelRatio());
                try {
                    renderer.setScissorTest(true);
                    for (const [i, eye] of stereo.entries()) {
                        renderer.setViewport(i * half, 0, half, canvas.height / renderer.getPixelRatio());
                        renderer.setScissor(i * half, 0, half, canvas.height / renderer.getPixelRatio());
                        renderer.render(scene, eye);
                    }
                } finally {
                    renderer.setViewport(viewport);
                    renderer.setScissor(scissor);
                    renderer.setScissorTest(test);
                }
            } else {
                renderer.render(scene, camera);
            }
            png = canvas.toDataURL("image/png").split(",")[1];
        }
    } finally {
        if (direct) renderer.renderBufferDirect = direct;
        if (previous) renderer.setRenderTarget(previous);
    }
    if (!png) return { error: "Empty renderer canvas" };

    const parts = [];
    let length = 0;
    const put = array => {
        length += array.byteLength;
        if (length > 160 * 1024 * 1024) throw new Error("Scene exceeds the 160 MiB transfer budget");
        parts.push(array);
    };
    const u = (...values) => put(new Uint32Array(values));
    const f = (...values) => put(new Float32Array(values));
    const rgb = (color, value = 0) => f(color?.r ?? value, color?.g ?? value, color?.b ?? value);
    const position = object => object.matrixWorld.elements.slice(12, 15);
    const gl = renderer.isWebGLRenderer ? renderer.getContext() : null;
    const msaa = gl ? gl.getContextAttributes()?.antialias : renderer.samples > 1;
    const clear = scene.background?.isColor ? scene.background :
        renderer.getClearColor?.({ copy(color) { return Object.assign(this, color); } });
    /*
     * Inspect the effective depth convention after render. A requested reverse
     * buffer can fall back to ordinary depth when clip control is unavailable.
     */
    const reversed = renderer.capabilities?.reversedDepthBuffer && camera.reversedDepth;
    const raster = Number(!!msaa) | (reversed ? 2 : 0);
    const rasterIndex = parts.length;
    u(0x4252584e, canvas.width, canvas.height, raster, renderer.toneMapping || 0);
    f(renderer.toneMappingExposure ?? 1);
    rgb(clear);
    u(+!!pattern);
    if (pattern) {
        const m = pattern.uniforms;
        u(m.shape.value, m.blendingMode.value, +!!m.greyscale.value, +!!m.disable.value);
        f(m.radius.value, m.rotateR.value, m.rotateG.value, m.rotateB.value, m.scatter.value, m.blending.value);
        parts[rasterIndex][3] |= 4;
        reasons.add("native RGB halftone pass");
    }
    u(+!!bokeh);
    if (bokeh) {
        /*
         * Recover world distance from the depth shader's reversed smoothstep.
         * Linearize the circle of confusion around the focal plane for the
         * native Bokeh pass, limiting the radius to the submitted ring count.
         */
        const { lens, rings } = bokeh;
        const depth = lens.focalDepth.value, near = camera.near, far = camera.far;
        const t = Math.max(0, Math.min(1, near*(far-depth)/(depth*(far-near))));
        const x = 0.5 - Math.sin(Math.asin(1-2*t)/3);
        const radius = (rings || 3) * lens.maxblur.value / canvas.width;
        const slope = 6*x*(1-x) / (far*near);
        const aperture = radius * slope * lens.focalLength.value**2 / (30*lens.fstop.value);
        f(near + x*(far-near), aperture, radius);
        reasons.add("native depth of field without chromatic fringe");
    }
    /*
     * An array camera's parent is only a container. Each child owns its
     * projection and bottom-left viewport in drawing-buffer pixels.
     */
    const lens = eye => {
        u(+!!eye.isOrthographicCamera);
        /*
         * StereoCamera updates its projection directly. The nominal FOV
         * on the child cameras does not describe the asymmetric frustum.
         */
        const m = eye.projectionMatrix.elements;
        if (stereo) f(eye.near, eye.far, 360 * Math.atan(1 / m[5]) / Math.PI, m[5] / m[0], 1,
            m[8] / m[0], 0, 0, 0);
        else f(eye.near, eye.far, eye.fov || 45, eye.aspect || 1, eye.zoom,
            eye.left || 0, eye.right || 0, eye.top || 0, eye.bottom || 0);
        put(new Float32Array(eye.matrixWorld.elements));
    };
    lens(camera);
    const eyes = stereo ?? (camera.isArrayCamera ? camera.cameras : []);
    u(eyes.length);
    for (const [index, eye] of eyes.entries()) {
        lens(eye);
        const { x, y, z, w } = stereo ?
            { x: index * canvas.width / 2, y: 0, z: canvas.width / 2, w: canvas.height } : eye.viewport;
        f(x, canvas.height - y - w, z, w);
    }
    const planes = list => {
        u(list?.length ?? 0);
        for (const plane of list ?? []) {
            f(plane.normal.x, plane.normal.y, plane.normal.z, plane.constant);
        }
    };
    planes(renderer.clippingPlanes);
    u(+!!renderer.localClippingEnabled);

    const fog = scene.fog;
    u(fog?.isFog ? 1 : fog?.isFogExp2 ? 2 : 0);
    rgb(fog?.color);
    f(fog?.near ?? fog?.density ?? 0, fog?.far ?? 0);
    // Only use CPU-owned source radiance or the actual observed room. Never sample
    // a browser render target to supply pixels to a native backend.
    const sky = scene.background?.isTexture ? scene.background : scene.backgroundNode?.value;
    /*
     * An authored cubemap can also be bound only to a material. Reuse
     * that source without treating it as scene illumination.
     */
    const resolve = value => window.__nerionRadiance.get(value) ?? value;
    /*
     * Preserve the orientation without mutating an author's Euler order.
     * The packet and Nerion both use intrinsic XYZ angles in radians.
     */
    const xyz = angles => {
        if (!angles) return [0, 0, 0];
        const rotation = angles.order === "XYZ" ? angles : angles.clone().reorder("XYZ");
        return [rotation.x, rotation.y, rotation.z];
    };
    let materialCube, atmosphere, probe, intensity, liveCube, probeRotation;
    let implicit = false, mixed = false;
    scene.traverseVisible(node => {
        if (node.type === "CubeCamera" && node.renderTarget?.texture && node.children[0]?.isPerspectiveCamera) {
            liveCube = node;
        }
        if (node.isSky && node.layers.test(camera.layers)) atmosphere = node.material.uniforms;
        if (!node.layers.test(camera.layers)) return;
        for (const m of Array.isArray(node.material) ? node.material : [node.material]) {
            const map = resolve(m?.envMap);
            if (!materialCube && map?.isCubeTexture && !map.isRenderTargetTexture) materialCube = map;
            if (!m?.isMeshStandardMaterial) continue;
            if (!map) {
                implicit = true;
                continue;
            }
            const rotation = xyz(m.envMapRotation);
            if (probe && (probe !== map || intensity !== m.envMapIntensity ||
                rotation.some((angle, index) => angle !== probeRotation[index]))) mixed = true;
            probe = map;
            probeRotation = rotation;
            intensity = m.envMapIntensity;
        }
    });
    /*
     * Promote a shared explicit PBR probe only if every standard surface
     * uses it. A background alone must never switch on scene illumination.
     */
    const shared = probe && !mixed && !implicit;
    const lighting = shared ? probe : resolve(scene.environment);
    if (probe && !shared) reasons.add("independent material environments");
    const flatSky = sky?.isTexture && sky.mapping === 300 && !sky.isRenderTargetTexture &&
        !sky.isVideoTexture && !sky.isCubeTexture && sky.image?.width && !camera.isArrayCamera && !stereo;
    const source = lighting || (sky?.isTexture && !flatSky ? resolve(sky) : materialCube);
    const background = source && resolve(sky) === source;
    let hdr = source?.image;
    const nodeSky = !!background && scene.backgroundNode?.value === sky;
    const converted = !!source && (source.isColor || (background && sky !== source) ||
        (lighting && !shared && source !== scene.environment));
    const encoded = source?.isPMREMTexture && window.__nerionKtx.get(source.source);
    if ((nodeSky || [303, 304].includes(source?.mapping)) && hdr instanceof HTMLImageElement && hdr.height && hdr.width === 2 * hdr.height &&
        source.colorSpace === "srgb" && hdr.width <= 8192) {
        /*
         * Decode an equirectangular source image independently of the canvas.
         * The native environment input accepts at most 2048 by 1024 texels.
         */
        const width = Math.min(2048, hdr.width), height = width / 2;
        const context = new OffscreenCanvas(width, height).getContext("2d");
        context.drawImage(hdr, 0, 0, width, height);
        const bytes = context.getImageData(0, 0, width, height).data;
        const lut = Float32Array.from({ length: 256 }, (_, i) => i < 11
            ? i / (255 * 12.92) : Math.pow((i / 255 + 0.055) / 1.055, 2.4));
        if (width !== hdr.width) reasons.add("resampled source panorama");
        hdr = { width, height, data: Float32Array.from(bytes, value => lut[value]) };
    }
    /*
     * Only CPU-owned faces are allowed. Store their original orientation for
     * specular lookup and reproject to top-down longitude/latitude for the sky.
     */
    const faces = source?.isCubeTexture && !source.isRenderTargetTexture &&
        Array.isArray(hdr) && hdr.length === 6 && hdr.every(image => image instanceof HTMLImageElement &&
            image.width > 0 && image.width === image.height && image.width === hdr[0].width)
        ? hdr : null;
    if (faces) {
        const side = Math.min(1024, faces[0].width);
        const ctx = new OffscreenCanvas(side, side).getContext("2d", { willReadFrequently: true });
        const images = faces.map(image => {
            ctx.drawImage(image, 0, 0, side, side);
            return ctx.getImageData(0, 0, side, side).data;
        });
        hdr = { side, images };
        reasons.add("reprojected cube source");
    }
    /*
     * HDRCubeTextureLoader stores a DataTexture per face. Samples are linear
     * half or full floats. Keep highlights above one and invert X exactly once
     * for authored cubes, matching Three's cubemap-to-environment convention.
     */
    const cube = source?.isCubeTexture && !source.isRenderTargetTexture && Array.isArray(hdr) &&
        hdr.length === 6 ? hdr.map(face => face?.image ?? face?.mipmaps?.[0] ?? face) : null;
    const floating = !encoded && cube && cube.every(face => face?.width > 0 && face.width <= 4096 &&
        face.width === face.height && face.width === cube[0].width &&
        (face.data instanceof Uint16Array || face.data instanceof Float32Array) &&
        face.data.length === 4 * face.width * face.width);
    if (floating) {
        const side = cube[0].width, width = Math.min(2048, side * 4), height = width / 2;
        const pixels = cube.map(({ data }) => data instanceof Uint16Array
            ? new Float16Array(data.buffer, data.byteOffset, data.length) : data);
        const data = new Float32Array(width * height * 4);
        const direction = Array.from({ length: width }, (_, col) => {
            const angle = ((col + 0.5) / width - 0.5) * 2 * Math.PI;
            return [-Math.cos(angle), Math.sin(angle)];
        });
        for (let row = 0; row < height; ++row) {
            const angle = (row + 0.5) * Math.PI / height;
            const y = Math.cos(angle), radius = Math.sin(angle);
            for (let col = 0; col < width; ++col) {
                const x = radius * direction[col][0], z = radius * direction[col][1];
                const major = Math.max(Math.abs(x), Math.abs(y), Math.abs(z));
                let face, s, t;
                if (major === Math.abs(x)) {
                    face = x > 0 ? 0 : 1;
                    s = x > 0 ? -z : z;
                    t = -y;
                } else if (major === Math.abs(y)) {
                    face = y > 0 ? 2 : 3;
                    s = x;
                    t = y > 0 ? z : -z;
                } else {
                    face = z > 0 ? 4 : 5;
                    s = z > 0 ? x : -x;
                    t = -y;
                }
                /*
                 * Bilinear reconstruction avoids turning bright subpixel
                 * emitters into isolated nearest-neighbour impulses.
                 */
                const u = Math.max(0, Math.min(side - 1, (s / major + 1) * side * 0.5 - 0.5));
                const v = Math.max(0, Math.min(side - 1, (t / major + 1) * side * 0.5 - 0.5));
                const i = Math.floor(u), j = Math.floor(v), a = u - i, b = v - j;
                const p = pixels[face], offset = 4 * (j * side + i);
                const dx = i + 1 < side ? 4 : 0, dy = j + 1 < side ? side * 4 : 0;
                for (let channel = 0; channel < 3; ++channel) {
                    const k = offset + channel;
                    data[(row * width + col) * 4 + channel] =
                        (1 - b) * ((1 - a) * p[k] + a * p[k + dx]) +
                        b * ((1 - a) * p[k + dy] + a * p[k + dx + dy]);
                }
            }
        }
        hdr = { width, height, data };
        reasons.add("reprojected HDR cube source");
    } else if (source?.isColor) {
        const texel = [source.r, source.g, source.b, 1];
        hdr = { width: 2, height: 1, data: new Float32Array([...texel, ...texel]) };
    }
    const roomProbe = !!source && room && source.isRenderTargetTexture;
    const panorama = !!source && (floating || converted || nodeSky || [303, 304].includes(source.mapping)) && hdr?.data &&
        hdr.width === 2 * hdr.height && hdr.width <= 2048 && hdr.data.length === hdr.width * hdr.height * 4 &&
        (hdr.data instanceof Uint16Array || hdr.data instanceof Float32Array);
    /*
     * A procedural sky occupies the far plane. Draw it from its physical
     * uniforms rather than replaying the enclosing box as opaque geometry.
     */
    const skyModel = atmosphere && !panorama && !roomProbe && !faces && !encoded;
    if (source && !roomProbe && !panorama && !faces && !skyModel && !encoded) reasons.add("unavailable environment source");
    if (scene.background?.isTexture && !background && !flatSky) reasons.add("independent background texture");
    if (roomProbe) reasons.add("reconstructed room prefilter");
    u(encoded ? 5 : roomProbe ? 1 : panorama ? 2 : faces ? 3 : skyModel ? 4 : 0, +!!lighting, +!!(background || skyModel));
    const [lx, ly, lz] = shared ? probeRotation : xyz(scene.environmentRotation);
    const [sx, sy, sz] = xyz(scene.backgroundRotation);
    f((shared ? intensity : scene.environmentIntensity) ?? 1, ly,
        scene.backgroundIntensity ?? 1, sy, scene.backgroundBlurriness || 0, lx, lz, sx, sz);
    if (encoded) {
        u(encoded.length);
        put(encoded);
        reasons.add("authored KTX2 roughness chain");
    }
    if (skyModel) {
        const sun = atmosphere.sunPosition.value;
        f(sun.x, sun.y, sun.z, atmosphere.rayleigh.value, atmosphere.turbidity.value,
            atmosphere.mieCoefficient.value, atmosphere.mieDirectionalG.value, +atmosphere.showSunDisc.value);
        reasons.add("analytic clear sky without procedural clouds");
    }
    if (faces) {
        u(hdr.side, +(source.colorSpace === "srgb"));
        for (const face of hdr.images) put(face);
    }
    if (panorama) {
        u(hdr.width, hdr.height);
        const rgb = new Float32Array(hdr.width * hdr.height * 3);
        const values = hdr.data instanceof Uint16Array
            ? new Float16Array(hdr.data.buffer, hdr.data.byteOffset, hdr.data.length) : hdr.data;
        for (let i = 0; i < rgb.length / 3; i++) {
            const row = Math.floor(i / hdr.width);
            const start = (((floating || source.flipY) ? row : hdr.height - row - 1) * hdr.width + i % hdr.width) * 4;
            for (let c = 0; c < 3; ++c) rgb[i * 3 + c] = Math.max(0, values[start + c]);
        }
        put(rgb);
    }

    /*
     * A live mirror needs a fresh native capture of the same scene.
     * Transfer the lens and world position, never the six browser faces.
     */
    if (liveCube) {
        let used = false;
        scene.traverseVisible(node => {
            if (node.material?.envMap === liveCube.renderTarget.texture) used = true;
        });
        if (!used || faces) liveCube = null;
    }
    u(+!!liveCube);
    if (liveCube) {
        const eye = liveCube.children[0];
        u(Math.min(1024, liveCube.renderTarget.width), +(liveCube.renderTarget.texture.type !== 1009));
        f(eye.near, eye.far, ...position(liveCube));
        reasons.add("native cube camera at frozen pose");
    }

    /*
     * Only attribute bytes are read here. The reference framebuffer is never
     * used to construct geometry, vertex colors or a material texture.
     */
    const streams = new Map();
    const attributes = (data, stride, normalized = false) => {
        const value = index => normalized ? data[index] / 255 : data[index];
        return { count: data.length / stride, itemSize: stride,
            getX: i => value(i * stride), getY: i => value(i * stride + 1),
            getZ: i => value(i * stride + 2), getW: i => value(i * stride + 3) };
    };
    const readGlBuffer = attribute => {
        if (!gl || !attribute?.isGLBufferAttribute || streams.has(attribute)) return;
        const type = attribute.type === gl.FLOAT ? Float32Array :
            attribute.type === gl.UNSIGNED_BYTE ? Uint8Array : null;
        const size = attribute.count * attribute.itemSize;
        if (!type || !Number.isSafeInteger(size) || size <= 0 || size > 12800000) return;
        const prior = gl.getParameter(gl.COPY_READ_BUFFER_BINDING);
        try {
            gl.bindBuffer(gl.COPY_READ_BUFFER, attribute.buffer);
            if (gl.getBufferParameter(gl.COPY_READ_BUFFER, gl.BUFFER_SIZE) < size * type.BYTES_PER_ELEMENT) return;
            const data = new type(size);
            gl.getBufferSubData(gl.COPY_READ_BUFFER, 0, data);
            streams.set(attribute, attributes(data, attribute.itemSize, type === Uint8Array && attribute.normalized));
            reasons.add("GL vertex buffer snapshot");
        } finally {
            gl.bindBuffer(gl.COPY_READ_BUFFER, prior);
        }
    };
    const pending = [];
    scene.traverseVisible(node => {
        const input = node.geometry?.attributes;
        if (!input) return;
        for (const key of ["position", "normal", "uv", "color"]) readGlBuffer(input[key]);
        const attribute = node.material?.positionNode;
        const key = attribute?.getAttributeName?.();
        const storage = input[key];
        if (key && storage?.isStorageBufferAttribute && storage.count <= 3200000 &&
            renderer.isWebGPURenderer && storage.array instanceof Float32Array) {
            /*
             * Queue the copy immediately after render, before any asynchronous
             * animation callback can mutate the submitted storage buffer.
             */
            pending.push(renderer.getArrayBufferAsync(storage).then(bytes => {
                const data = new Float32Array(bytes);
                const stride = data.length / storage.count;
                if (stride === 3 || stride === 4) {
                    streams.set(input.position, attributes(data, stride));
                    reasons.add("computed vertex snapshot");
                }
            }));
        }
    });
    if (pending.length) await Promise.all(pending);
    const lights = [], meshes = [], materials = new Map(), geometries = new Map();
    /*
     * Lower the periodic line-distance test to a nearest-filtered alpha strip.
     * Use the smallest exact rational period, with no mip levels that could
     * blend separate dashes. Never replace a user texture or approximate an
     * unrepresentable duty cycle without reporting it.
     */
    const patterns = new Map();
    const patternFor = material => {
        if (!material.isLineDashedMaterial) return null;
        if (patterns.has(material)) return patterns.get(material);
        const period = material.dashSize + material.gapSize;
        const duty = material.dashSize / period;
        if (!material.map && !material.alphaMap && !material.transparent && !material.alphaTest &&
            material.opacity === 1 && period > 0 && duty > 0 && duty < 1 && Number.isFinite(material.scale)) {
            for (let width = 1; width <= 1024; ++width) {
                const solid = Math.round(width * duty);
                if (solid / width !== duty) continue;
                const data = new Uint8Array(width * 4).fill(255);
                for (let i = solid; i < width; ++i) data[4 * i + 3] = 0;
                const pattern = { frequency: material.scale / period, map: {
                    uuid: "dash-" + solid + "-" + width, image: { data, width, height: 1 },
                    format: 1023, type: 1009, wrapS: 1000, wrapT: 1001, magFilter: 1003, minFilter: 1003
                } };
                patterns.set(material, pattern);
                return pattern;
            }
        }
        reasons.add("unsupported dash pattern");
        patterns.set(material, null);
        return null;
    };
    const table = (values, key, make) => {
        if (!values.has(key)) values.set(key, { id: values.size, ...make() });
        return values.get(key).id;
    };
    const collect = node => {
        if (!node.layers.test(camera.layers) || (skyModel && node.isSky)) return;
        if (node.isLight) {
            const type = node.isSunLight ? 8 : node.isAmbientLight ? 1 : node.isDirectionalLight ? 2 :
                node.isPointLight ? 3 : node.isHemisphereLight ? 4 : node.isSpotLight ? 5 :
                node.isRectAreaLight ? 6 : node.isLightProbe && node.sh?.coefficients ? 7 : 0;
            if (type) lights.push({ type, node });
            else reasons.add("unsupported light");
            return;
        }
        const geometry = node.geometry;
        if (!geometry) return;
        const pos = streams.get(geometry.attributes?.position) ?? geometry.attributes?.position;
        if (!pos?.count || !pos.getX || pos.isGLBufferAttribute || pos.isStorageBufferAttribute) {
            reasons.add("GPU-generated vertices");
            return;
        }
        if (node.isSprite && node.count > 1) reasons.add("procedural sprite instances");
        const topology = node.isPoints ? 1 : node.isLineSegments ? 2 :
            node.isLineLoop ? 4 : node.isLine ? 3 : 0;
        const animated = node.isSkinnedMesh || node.morphTargetInfluences?.some(Boolean);
        if (animated) reasons.add("baked vertex pose");
        let groups = !scene.overrideMaterial && Array.isArray(node.material)
            ? geometry.groups : [{ start: 0, count: Infinity, materialIndex: 0 }];
        if (node.isBatchedMesh) {
            groups = [];
            /*
             * The r187 multi-draw list records the actual visible instance and
             * selected LOD, not just the highest resolution reserved range.
             * Keep transparent draws in submission order. Opaque instances
             * sharing a range can reuse a single geometry and material.
             */
            const visible = node._indirectTexture?.image?.data;
            const submitted = node._multiDrawCount > 0 && visible && !node.material.wireframe;
            const count = submitted ? node._multiDrawCount : node.instanceCount;
            const ranges = new Map();
            for (let i = 0; i < count; ++i) {
                const instance = submitted ? visible[i] : i;
                if (!submitted && !node.getVisibleAt(instance)) continue;
                const range = node.getGeometryRangeAt(node.getGeometryIdAt(instance));
                if (submitted) {
                    /*
                     * The LOD extension writes byte offsets directly and
                     * leaves the original batch stride at its default of one.
                     */
                    range.start = node._multiDrawStarts[i] / (geometry.index?.array.BYTES_PER_ELEMENT ?? 1);
                    range.count = node._multiDrawCounts[i];
                }
                const key = node.material.transparent ? i : range.start + "/" + range.count;
                if (!ranges.has(key)) ranges.set(key, { ...range, materialIndex: 0, instances: [] });
                ranges.get(key).instances.push(instance);
            }
            groups = [...ranges.values()];
            reasons.add(submitted ? "captured multi-draw ranges" : "expanded batch");
        }
        for (const group of groups) {
            const input = scene.overrideMaterial || (Array.isArray(node.material)
                ? node.material[group.materialIndex] : node.material);
            if (!input?.visible) continue;
            const material = window.__nerionDissolve(input, renderer, reasons);
            const start = Math.max(group.start, geometry.drawRange.start);
            let count = Math.min(group.start + group.count,
                geometry.drawRange.start + geometry.drawRange.count,
                geometry.index?.count ?? pos.count) - start;
            if (topology === 0) count -= count % 3;
            if (topology === 2) count -= count % 2;
            if (!(count > 0)) continue;
            /*
             * A shared geometry may be drawn with different texture matrices.
             * Bake the full affine transform only when all bound maps agree.
             */
            const bindings = [material.map, material.normalMap, material.roughnessMap, material.metalnessMap,
                material.emissiveMap, material.aoMap, material.alphaMap, material.bumpMap, material.lightMap,
                material.displacementMap, material.specularMap, material.transmissionMap, material.thicknessMap,
                material.clearcoatMap, material.clearcoatNormalMap, material.clearcoatRoughnessMap,
                material.specularColorMap, material.specularIntensityMap, material.sheenColorMap,
                material.sheenRoughnessMap, material.iridescenceMap, material.iridescenceThicknessMap,
                material.anisotropyMap, material.diffuseRoughnessMap]
                .filter(t => t?.matrix);
            for (const map of bindings) if (map.matrixAutoUpdate) map.updateMatrix();
            const primary = bindings[0];
            const common = primary && bindings.every(t => t.channel === primary.channel &&
                t.matrix.equals(primary.matrix));
            const secondary = primary && !common ? Math.max(...bindings.map(t => t.channel || 0)) : 0;
            if (secondary > 3) throw new Error("Unsupported texture coordinate channel");
            if (primary && !common && bindings.some(t => !t.matrix.equals(primary.matrix) ||
                t.matrix.elements.join() !== "1,0,0,0,1,0,0,0,1")) reasons.add("independent map coordinates");
            const channel = common ? primary.channel : 0;
            const uvKey = channel ? "uv" + channel : "uv";
            const transform = common && !node.isSprite && !node.isPoints ? primary.matrix.elements : null;
            const pattern = patternFor(material);
            const key = [animated ? node.uuid : geometry.uuid, topology, start, count, !!material.vertexColors,
                uvKey, secondary, transform?.join(","), pattern?.frequency, !!material.replaceVertexAlpha,
                node.morphTexture ? node.uuid : ""].join("/");
            const gid = table(geometries, key, () => ({ geometry, topology, start, count, node, animated, uvKey, transform,
                pattern, secondary, replaceVertexAlpha: !!material.replaceVertexAlpha,
                firstVertex: group.vertexStart ?? 0, vertexCount: group.vertexCount ?? pos.count,
                colors: !!material.vertexColors && !!geometry.attributes.color }));
            const mid = table(materials, material, () => ({ material, reflector: !!node.isReflector, secondary }));
            meshes.push({ node, gid, mid, instances: group.instances });
        }
    };
    if (flatSky) {
        /*
         * A UV background fills the viewport once and is independent of
         * eye rotation. Unproject its corners to a plane just inside the
         * far clip distance and keep the texture's own UV matrix.
         */
        const xyz = new Float32Array(12);
        const point = camera.position.clone();
        for (let i = 0; i < 4; ++i) {
            point.set(i & 1 ? 1 : -1, i & 2 ? 1 : -1, 0.999).applyMatrix4(camera.projectionMatrixInverse);
            point.toArray(xyz, 3*i);
        }
        collect({
            layers: camera.layers, position: camera.position, matrixWorld: camera.matrixWorld,
            geometry: { uuid: "uv-background", drawRange: { start: 0, count: 6 },
                attributes: { position: attributes(xyz, 3), uv: attributes([0,0,1,0,0,1,1,1], 2) },
                index: attributes([0,1,2,2,1,3], 1) },
            material: { visible: true, isMeshBasicMaterial: true, map: sky, side: 0,
                color: { r: 1, g: 1, b: 1 }, opacity: 1, depthTest: true, depthWrite: false,
                fog: false, blending: 0 }
        });
        reasons.add("UV background plane");
    }
    /*
     * Translate recognized attributes after the browser submission. The
     * adapter only sees objects, transforms and source texels, never PNGs.
     */
    const volumes = [];
    const projection = window.__nerionSpot(scene, camera, attributes, reasons);
    const indirect = window.__nerionProbes(scene, camera, attributes, reasons);
    scene.traverseVisible(node => {
        if (node.isMesh && node.layers.test(camera.layers) && node.material?.uniforms?.thicknessPower) {
            const draw = window.__nerionScattering(node, scene, camera, reasons);
            if (draw) return collect(draw);
        }
        /*
         * Preserve scalar samples, never the shaded proxy box. Only handle
         * known scalar ray programs, leaving unrelated 3D lookups untouched.
         */
        const fields = node.material?.uniforms;
        const grid = fields?.u_data?.value ?? fields?.map?.value;
        if (node.isMesh && node.layers.test(camera.layers) && node.material.visible &&
            grid?.isData3DTexture && grid.image.data && grid.format === 1028 &&
            (fields.u_renderstyle || fields.steps || (node.isInstancedMesh &&
                node.material.fragmentShader?.includes("gl_FragDepth")))) {
            if (node.isInstancedMesh && !node.count) return;
            volumes.push({ node, grid, fields });
            return;
        }
        /*
         * This affine varying expression can be evaluated per vertex on
         * flat faces. The following screen consumes RGB only.
         */
        if (pattern && node.material?.fragmentShader?.includes("abs( vNormal ) + vec3( vUV")) {
            const { position, uv, normal } = node.geometry.attributes;
            const data = new Float32Array(3 * position.count);
            for (let i = 0; i < position.count; ++i) {
                data[3*i] = Math.abs(normal.getX(i)) + uv.getX(i);
                data[3*i+1] = Math.abs(normal.getY(i)) + uv.getY(i);
                data[3*i+2] = Math.abs(normal.getZ(i));
            }
            const geometry = Object.assign(Object.create(node.geometry), {
                attributes: { ...node.geometry.attributes, color: attributes(data, 3) }
            });
            const material = { isMeshBasicMaterial: true, visible: true, side: 0, depthTest: true,
                depthWrite: true, opacity: 1, blending: 1, vertexColors: true, color: { r: 1, g: 1, b: 1 } };
            return collect(Object.assign(Object.create(node), { material, geometry }));
        }
        if (node.isRefractor && node.material.uniforms?.tDudv?.value) {
            /*
             * A projected water sheet must sample the opaque scene behind
             * it. Use the native transmission queue so foreground depth is
             * preserved. DuDv and normal maps have different conventions.
             */
            const material = { isMeshPhysicalMaterial: true, isMeshStandardMaterial: true,
                visible: true, side: node.material.side, color: { r: 1, g: 1, b: 1 },
                depthTest: true, depthWrite: true, opacity: 1, blending: 1,
                transmission: 1, metalness: 0, roughness: 0, thickness: 0, ior: 1 };
            reasons.add("planar transmission without animated DuDv");
            return collect(Object.assign(Object.create(node), { material }));
        }
        if (projection?.hemispheres.has(node)) return;
        if (projection?.draws.has(node)) return collect(projection.draws.get(node));
        if (node.isLensflare || indirect?.grids.has(node)) return;
        if (indirect?.draws.has(node)) return collect(indirect.draws.get(node));
        if (!node.geometry || !node.layers.test(camera.layers)) return collect(node);
        for (const draw of window.__nerionAttributes(node, camera, attributes, reasons, canvas.height)) collect(draw);
    });
    for (const [i, { map, color, center, scale }] of elements.entries()) {
        /*
         * The raw flare shader multiplies its color directly in display
         * space. Store that product as an sRGB source so the ordinary
         * material's output transform does not encode the light twice.
         */
        const image = map.image;
        if (!image?.width || !image.height || image.width * image.height > 4194304) continue;
        const context = new OffscreenCanvas(image.width, image.height).getContext("2d");
        context.drawImage(image, 0, 0);
        const pixels = context.getImageData(0, 0, image.width, image.height);
        for (let j = 0; j < pixels.data.length; j += 4) {
            pixels.data[j] *= color.r;
            pixels.data[j + 1] *= color.g;
            pixels.data[j + 2] *= color.b;
        }
        const tinted = { uuid: [map.uuid, color.r, color.g, color.b].join(":"), image: pixels,
            colorSpace: "srgb", type: 1009, format: 1023, flipY: map.flipY,
            wrapS: map.wrapS, wrapT: map.wrapT, minFilter: map.minFilter, magFilter: map.magFilter };
        /*
         * Unproject each screen-space sprite at its submitted depth so
         * perspective projection preserves the requested pixel dimensions.
         */
        const xyz = new Float32Array(12);
        for (let j = 0; j < 4; ++j) {
            center.clone().set(center.x + (j & 1 ? scale.x : -scale.x),
                center.y + (j & 2 ? scale.y : -scale.y), center.z)
                .applyMatrix4(camera.projectionMatrixInverse).toArray(xyz, j * 3);
        }
        collect({
            layers: camera.layers, position: camera.position, matrixWorld: camera.matrixWorld,
            geometry: { uuid: "flare-" + i, drawRange: { start: 0, count: 6 },
                attributes: { position: attributes(xyz, 3), uv: attributes([0,0,1,0,0,1,1,1], 2) },
                index: attributes([0,1,2,2,1,3], 1) },
            material: { visible: true, isMeshBasicMaterial: true, map: tinted, side: 0,
                transparent: true, opacity: 1, depthTest: true, depthWrite: false, fog: false, blending: 2 }
        });
        reasons.add("additive lens elements without occlusion texture");
    }
    if (materials.size && [...materials.values()].every(({ material }) =>
        material.rawOutput || material.isMeshNormalMaterial)) {
        parts[rasterIndex][3] |= 4;
        /*
         * Raw shaders skip display encoding, but Three still converts its
         * clear color to the output space before clearing the framebuffer.
         */
        if (renderer.outputColorSpace === "srgb") {
            const background = parts[rasterIndex + 2];
            for (let i = 0; i < 3; ++i) {
                const value = background[i];
                background[i] = value <= 0.0031308 ? 12.92 * value : 1.055 * value ** (1 / 2.4) - 0.055;
            }
        }
    }
    if (volumes.length && !materials.size) parts[rasterIndex][3] |= 4;
    if (!meshes.length && !volumes.length && !skyModel && !(background && panorama)) return { error: "No visible, CPU-readable primitives" };
    u(lights.length);
    for (const { type, node } of lights) {
        u(type);
        rgb(node.color);
        rgb(node.groundColor);
        f(node.intensity, ...position(node), ...(node.target ? position(node.target) : [0, 0, 0]),
            node.distance || 0, node.decay ?? 2, node.angle || 0, node.penumbra || 0);
        const shadow = node.shadow;
        const camera = shadow?.camera;
        u(+!!(renderer.shadowMap?.enabled && node.castShadow && shadow), shadow?.mapSize.x || 512);
        f(camera?.near ?? 0.5, camera?.far ?? 500, shadow?.bias ?? 0, shadow?.normalBias ?? 0,
            shadow?.radius ?? 1, shadow?.intensity ?? 1, (camera?.right ?? 5) / (camera?.zoom || 1));
        if (type === 6) {
            f(node.width, node.height);
            put(new Float32Array(node.matrixWorld.elements));
        } else if (type === 7) {
            for (const value of node.sh.coefficients) f(value.x, value.y, value.z);
        }
    }

    const textures = new Map();
    /*
     * glTF often references a single packed image from multiple slots.
     * The uploaded texels may be shared when sampler and encoding agree.
     */
    let textureBytes = 0, decodedPixels = 0, useChannels = false;
    const textureIndex = (texture, disk = false) => {
        if (!texture) return 0;
        const image = texture.image;
        /*
         * ImageBitmap resolves orientation at creation. WebGL skips the
         * unpack flip for these images. Native matcap shaders already
         * invert the disk's vertical axis, unlike regular mesh UVs.
         */
        const flip = disk !== !!(texture.flipY && !(image instanceof ImageBitmap));
        const channel = useChannels ? texture.channel || 0 : 0;
        const binding = [texture.source?.uuid ?? texture.uuid, texture.colorSpace, flip, channel,
            texture.wrapS, texture.wrapT, texture.magFilter, texture.minFilter].join("/");
        if (textures.has(binding)) return textures.get(binding).id;
        let bytes = image?.data;
        /*
         * Only the 2D Basis profile has a native material decoder. Other
         * container formats keep their normal raw or unsupported handling.
         */
        const ktx = window.__nerionKtx.get(texture.source);
        const basis = ktx?.length >= 80 && new DataView(ktx.buffer).getUint32(12, true) === 0;
        const container = basis ? ktx : window.__nerionWebp.get(texture.source);
        if (!flip && !texture.isCubeTexture && container && image?.width && image?.height &&
            image.width * image.height <= 16777216 && container.length + textureBytes <= 96 * 1024 * 1024 &&
            decodedPixels + image.width * image.height <= 96 * 1024 * 1024) {
            decodedPixels += image.width * image.height;
            textureBytes += container.length;
            const id = textures.size + 1;
            textures.set(binding, { id, texture, flip, channel, data: container, width: image.width, height: image.height,
                encoded: container.length });
            reasons.add(basis ? "authored KTX2 material" : "embedded WebP material");
            return id;
        }
        /*
         * Linear EXR disks need the original binary16 texels. Clamping them
         * to bytes before tone mapping permanently loses specular highlights.
         */
        if (texture.isCompressedTexture && !image?.depth) {
            bytes = window.__nerionBlock(texture);
            if (bytes) reasons.add("decoded source blocks");
        }
        const half = bytes instanceof Uint16Array && texture.type === 1016 &&
            texture.format === 1023 && texture.colorSpace !== "srgb" &&
            bytes.length === image.width * image.height * 4;
        const raw = half || bytes && (bytes instanceof Uint8Array || bytes instanceof Uint8ClampedArray) &&
            (texture.isCompressedTexture || texture.format === 1023 && texture.type === 1009) &&
            bytes.length === image.width * image.height * 4;
        /*
         * A 4096-square RGBA8 atlas fits the same 64 MiB limit as an
         * eight-megapixel RGBA16F map. Apply the cap in bytes, not pixels.
         */
        if (!image?.width || !image?.height || image.width > 8192 || image.height > 8192 ||
            image.width * image.height * (half ? 8 : 4) > 64 * 1024 * 1024 ||
            textureBytes + image.width * image.height * (half ? 8 : 4) > 96 * 1024 * 1024 ||
            texture.isRenderTargetTexture || texture.isVideoTexture || image === renderer.domElement ||
            (texture.isCompressedTexture || bytes) && !raw) {
            reasons.add("dynamic, large or compressed texture");
            return 0;
        }
        try {
            let data = bytes;
            if (!raw) {
                const context = new OffscreenCanvas(image.width, image.height).getContext("2d");
                context.drawImage(image, 0, 0);
                data = context.getImageData(0, 0, image.width, image.height).data;
            }
            textureBytes += data.byteLength;
            if (texture.anisotropy > 1) reasons.add("anisotropic filter");
            const id = textures.size + 1;
            textures.set(binding, { id, texture, flip, channel, data, width: image.width, height: image.height,
                encoded: half ? 0xffffffff : 0 });
            return id;
        } catch {
            reasons.add("unreadable texture");
            return 0;
        }
    };
    u(materials.size);
    for (const { material: m, reflector, secondary } of materials.values()) {
        useChannels = !!secondary;
        const pattern = patterns.get(m);
        const kind = reflector ? 9 : m.isSpriteMaterial || m.isSpriteNodeMaterial ? 5 :
            m.isMeshMatcapMaterial ? 6 : m.isMeshToonMaterial ? 7 : m.isShadowMaterial ? 8 :
            m.isMeshNormalMaterial ? 4 : m.isMeshStandardMaterial ? 3 :
            m.isMeshPhongMaterial ? 2 : m.isMeshLambertMaterial ? 1 : 0;
        if (!kind && !m.isMeshBasicMaterial && !m.isLineBasicMaterial && !m.isPointsMaterial) {
            reasons.add("custom material");
        }
        if (!reflector && (m.isNodeMaterial || m.isShaderMaterial)) reasons.add("shader graph");
        if (m.blending > 5 || m.premultipliedAlpha) reasons.add("custom blend state");
        if (m.envMap || m.sheen || m.iridescence || m.anisotropy || m.clearcoatMap ||
            m.clearcoatNormalMap || m.clearcoatRoughnessMap) reasons.add("extended material");
        u(kind, m.side, +!!m.transparent, +!!m.depthTest, +!!m.depthWrite, +!!m.wireframe,
            +!!m.sizeAttenuation, textureIndex(pattern?.map ?? m.map), textureIndex(m.normalMap),
            textureIndex(m.roughnessMap), textureIndex(m.metalnessMap));
        rgb(reflector ? m.uniforms.color.value : m.color, 1);
        rgb(m.emissive);
        rgb(m.specular);
        f(m.opacity, pattern ? 0.5 : m.alphaTest || 0, m.shininess ?? 30, m.metalness || 0, m.roughness ?? 1,
            m.emissiveIntensity ?? 1, m.normalScale?.x ?? 1, m.normalScale?.y ?? 1,
            m.transmission || 0, m.ior ?? 1.5, m.thickness || 0, kind === 5 ? m.rotation || 0 : m.size || 1);
        u(textureIndex(m.emissiveMap), textureIndex(m.aoMap), textureIndex(m.alphaMap),
            textureIndex(m.bumpMap), textureIndex(m.displacementMap), textureIndex(m.specularMap),
            window.__nerionHistories.has(m.lightMap) ? 0 : textureIndex(m.lightMap), textureIndex(m.matcap, true), textureIndex(m.gradientMap),
            textureIndex(m.transmissionMap), textureIndex(m.thicknessMap));
        u(+!!m.flatShading, +!!m.alphaHash, +!!m.alphaToCoverage, +!!m.polygonOffset,
            +(m.normalMapType === 1), m.blending <= 5 ? m.blending : 1, +(m.fog !== false), +(m.colorWrite !== false));
        f(m.aoMapIntensity ?? 1, m.bumpScale ?? 1, m.displacementScale ?? 1, m.displacementBias ?? 0,
            m.lightMapIntensity ?? 1, m.clearcoat ?? 0, m.clearcoatRoughness ?? 0, m.dispersion ?? 0,
            m.polygonOffsetFactor ?? 0, m.polygonOffsetUnits ?? 0, m.specularIntensity ?? 1);
        rgb(m.specularColor, 1);
        /*
         * Preserve the physical layers independently. Their maps can share
         * texels but use different channels in the material shader.
         */
        f(m.clearcoatNormalScale?.x ?? 1, m.clearcoatNormalScale?.y ?? 1,
            m.anisotropy ?? 0, m.anisotropyRotation ?? 0, m.iridescence ?? 0, m.iridescenceIOR ?? 1.3,
            m.iridescenceThicknessRange?.[0] ?? 100, m.iridescenceThicknessRange?.[1] ?? 400,
            m.sheen ?? 0, m.sheenRoughness ?? 0, m.diffuseRoughness ?? 0,
            Number.isFinite(m.attenuationDistance) ? m.attenuationDistance : 0);
        rgb(m.sheenColor);
        rgb(m.attenuationColor, 1);
        u(textureIndex(m.clearcoatMap), textureIndex(m.clearcoatNormalMap), textureIndex(m.clearcoatRoughnessMap),
            textureIndex(m.anisotropyMap), textureIndex(m.iridescenceMap), textureIndex(m.iridescenceThicknessMap),
            textureIndex(m.sheenColorMap), textureIndex(m.sheenRoughnessMap), textureIndex(m.diffuseRoughnessMap),
            textureIndex(m.specularColorMap), textureIndex(m.specularIntensityMap));
        if (faces || liveCube) {
            /*
             * Separate cube loaders can return distinct image objects for
             * the same six URLs. Compare ordered source URLs as well.
             */
            const images = m.envMap?.image;
            const bound = liveCube ? m.envMap === liveCube.renderTarget.texture :
                images?.length === 6 && images.every((face, i) =>
                face === faces[i] || (face?.src && face.src === faces[i]?.src));
            u(+!!bound, +(m.envMap?.mapping === 302), m.combine ?? 0);
            f(m.reflectivity ?? 1, m.refractionRatio ?? 0.98, ...xyz(m.envMapRotation));
            /*
             * A cloned texture may share level zero but own different source
             * mip faces. Estimate the footprint at the sphere center; the
             * native atlas still performs the directional lookup per pixel.
             */
            const receiver = bound && faces && m.envMap?.mipmaps?.length
                ? meshes.find(entry => entry.mid === materials.get(m)?.id)?.node : null;
            const radius = receiver?.geometry?.parameters?.radius;
            const levels = m.envMap?.mipmaps;
            let selected;
            if (bound && faces && levels?.length && receiver?.geometry.type === "SphereGeometry" && radius > 0) {
                const center = receiver.position.clone().setFromMatrixPosition(receiver.matrixWorld)
                    .applyMatrix4(camera.matrixWorldInverse);
                const pixels = radius * receiver.matrixWorld.getMaxScaleOnAxis() * canvas.height *
                    camera.projectionMatrix.elements[5] / (2*(camera.isPerspectiveCamera ? -center.z : 1));
                const lod = Math.min(levels.length, Math.ceil(Math.log2(faces[0].width/pixels)));
                const mip = levels[lod-1]?.image;
                if (mip?.length === 6 && mip.every(face => face instanceof HTMLImageElement &&
                    face.width === mip[0].width && face.height === face.width && face.width && face.width <= 512)) {
                    selected = mip;
                }
            }
            u(selected?.[0].width ?? 0);
            if (selected) {
                const size = selected[0].width;
                const ctx = new OffscreenCanvas(size, size).getContext("2d", { willReadFrequently: true });
                for (const face of selected) {
                    ctx.drawImage(face, 0, 0);
                    put(ctx.getImageData(0, 0, size, size).data);
                }
                reasons.add("authored cube mip at object footprint");
            }
        }
        planes(renderer.localClippingEnabled ? m.clippingPlanes : null);
        u(+!!m.clipIntersection, +!!m.clipShadows, +!!m.forceSinglePass);
        if (m.blending === 5) {
            /*
             * Three defaults missing alpha fields to the corresponding
             * color settings. Resolve them before writing the packet.
             */
            u(m.blendSrc - 200, m.blendDst - 200, m.blendEquation - 100,
                (m.blendSrcAlpha ?? m.blendSrc) - 200, (m.blendDstAlpha ?? m.blendDst) - 200,
                (m.blendEquationAlpha ?? m.blendEquation) - 100);
            rgb(m.blendColor);
            f(m.blendAlpha ?? 0);
        }
    }
    u(textures.size);
    for (const { texture, data, width, height, encoded, flip, channel } of textures.values()) {
        u(channel);
        u(width, height, +(texture.colorSpace === "srgb"), +!!flip,
            texture.wrapS, texture.wrapT, texture.magFilter, texture.minFilter, encoded ?? 0);
        put(data);
    }
    u(geometries.size);
    let vertices = 0;
    for (const { geometry, topology, start, count, node, animated, uvKey, transform, colors, pattern, secondary,
                 firstVertex: baseVertex, vertexCount, replaceVertexAlpha } of geometries.values()) {
        const readable = attribute => {
            if (streams.has(attribute)) return streams.get(attribute);
            if (!attribute || attribute.array || !window.__nerionUploaded.has(attribute)) return attribute;
            reasons.add("retained upload data");
            return Object.assign(Object.create(attribute), { array: window.__nerionUploaded.get(attribute) });
        };
        const { position, normal, [uvKey]: uv, color, lineDistance } = Object.fromEntries(
            Object.entries(geometry.attributes).map(([key, attribute]) => [key, readable(attribute)]));
        /*
         * Each batched range references its own segment of one large allocation.
         * Rebase the original indices instead of duplicating the entire arena.
         */
        const index = readable(geometry.index);
        let firstVertex = baseVertex, size = vertexCount;
        if (node.isBatchedMesh && index && count <= 12000000) {
            /*
             * LOD extensions can reference another reserved range. Use the
             * selected index stream to determine the actual vertex window.
             */
            let high = 0;
            firstVertex = position.count;
            for (let j = 0; j < count; ++j) {
                const vertex = index.getX(start + j);
                firstVertex = Math.min(firstVertex, vertex);
                high = Math.max(high, vertex);
            }
            size = high - firstVertex + 1;
        }
        if (firstVertex < 0 || firstVertex + size > position.count) throw new Error("Invalid vertex range");
        vertices += size;
        if (vertices > 3200000 || count > 12000000) throw new Error("Geometry exceeds replay budget");
        u(topology, size, count, +colors);
        const stream = new Float32Array(size * (colors ? 12 : 8));
        let offset = 0;
        const v = node.position.clone();
        /*
         * Skin directions with homogeneous W = 0 so translations never
         * contaminate the normal. Apply morph deltas in bind space first.
         */
        const n = node.position.clone();
        const vec = node.isSkinnedMesh ? renderer.getViewport({ copy: value => value.clone() }) : null;
        const morphNormals = geometry.morphAttributes?.normal;
        for (let i = firstVertex; i < firstVertex + size; i++) {
            if (animated && node.getVertexPosition) node.getVertexPosition(i, v);
            else v.fromBufferAttribute(position, i);
            stream[offset++] = v.x;
            stream[offset++] = v.y;
            stream[offset++] = v.z;
            /*
             * Keep the cumulative distance continuous across vertices. Taking
             * the fractional part here would interpolate across a pattern seam.
             */
            const x = pattern ? (lineDistance?.getX(i) ?? 0) * pattern.frequency : uv?.getX(i) ?? 0;
            const y = pattern ? 0.5 : uv?.getY(i) ?? 0;
            stream[offset++] = transform ? transform[0]*x + transform[3]*y + transform[6] : x;
            stream[offset++] = transform ? transform[1]*x + transform[4]*y + transform[7] : y;
            n.set(normal?.getX(i) ?? 0, normal?.getY(i) ?? 0, normal?.getZ(i) ?? 1);
            if (animated && normal && morphNormals) {
                for (let j = 0; j < morphNormals.length; ++j) {
                    const weight = node.morphTargetInfluences[j];
                    if (!weight) continue;
                    v.fromBufferAttribute(morphNormals[j], i);
                    if (!geometry.morphTargetsRelative) {
                        v.x -= normal.getX(i);
                        v.y -= normal.getY(i);
                        v.z -= normal.getZ(i);
                    }
                    n.addScaledVector(v, weight);
                }
            }
            if (vec && normal) n.copy(node.applyBoneTransform(i, vec.set(n.x, n.y, n.z, 0)));
            stream[offset++] = n.x;
            stream[offset++] = n.y;
            stream[offset++] = n.z;
            if (colors) {
                stream[offset++] = color.getX(i);
                stream[offset++] = color.getY(i);
                stream[offset++] = color.getZ(i);
                stream[offset++] = color.itemSize > 3 && !replaceVertexAlpha ? color.getW(i) : 1;
            }
        }
        put(stream);
        const order = new Uint32Array(count);
        for (let i = 0; i < count; i++) {
            order[i] = (index?.getX(start + i) ?? start + i) - firstVertex;
            if (order[i] >= size) throw new Error("Index outside captured vertex range");
        }
        put(order);
        /*
         * Extra UV streams and instanced deltas remain in the same vertex
         * order as the rebased geometry. Never expand geometry per placement.
         */
        u(secondary || 0);
        for (let channel = 1; channel <= secondary; ++channel) {
            const set = readable(geometry.attributes["uv" + channel]);
            const coords = new Float32Array(size * 2);
            if (set) for (let i = 0; i < size; ++i) {
                coords[i * 2] = set.getX(i + firstVertex);
                coords[i * 2 + 1] = set.getY(i + firstVertex);
            }
            put(coords);
        }
        const targets = node.morphTexture && node.count > 1 ? geometry.morphAttributes.position : null;
        u(targets?.length ?? 0);
        for (const [slot, attribute] of (targets ?? []).entries()) {
            const normals = morphNormals?.[slot];
            u(+!!geometry.morphTargetsRelative, +!!normals);
            for (const input of normals ? [attribute, normals] : [attribute]) {
                const values = new Float32Array(size * 3);
                for (let i = 0; i < size; ++i) {
                    values[3 * i] = input.getX(i + firstVertex);
                    values[3 * i + 1] = input.getY(i + firstVertex);
                    values[3 * i + 2] = input.getZ(i + firstVertex);
                }
                put(values);
            }
        }
    }

    u(meshes.length);
    let placements = 0;
    for (const { node, gid, mid, instances } of meshes) {
        u(+!!node.castShadow, +!!node.receiveShadow);
        const count = instances?.length ?? (node.isInstancedMesh ? node.count : 1);
        placements += count;
        if (placements > 1048576) throw new Error("Too many instances");
        if (instances) {
            const transform = node.matrixWorld.clone();
            const hasColor = !!node._colorsTexture;
            u(gid, mid, count, +hasColor);
            const matrices = new Float32Array(count * 16);
            const tints = hasColor ? new Float32Array(count * 3) : null;
            for (let i = 0; i < count; ++i) {
                node.getMatrixAt(instances[i], transform);
                if (count === 1) transform.premultiply(node.matrixWorld);
                matrices.set(transform.elements, 16 * i);
                if (hasColor) {
                    const start = 4 * instances[i];
                    tints.set(node._colorsTexture.image.data.subarray(start, start + 3), 3 * i);
                }
            }
            if (count > 1) put(new Float32Array(node.matrixWorld.elements));
            put(matrices);
            if (hasColor) put(tints);
            continue;
        }
        u(gid, mid, count, +!!node.instanceColor);
        const transform = node.matrixWorld.clone();
        if (node.isInstancedMesh && count === 1) {
            transform.multiply(transform.clone().fromArray(node.instanceMatrix.array));
        }
        put(new Float32Array(transform.elements));
        if (node.isInstancedMesh && count > 1) {
            put(new Float32Array(node.instanceMatrix.array.subarray(0, count * 16)));
        }
        if (node.instanceColor) put(new Float32Array(node.instanceColor.array.subarray(0, count * 3)));
        if (node.morphTexture && count > 1 && node.geometry.morphAttributes.position?.length) {
            const image = node.morphTexture.image;
            const stride = node.geometry.morphAttributes.position.length + 1;
            if (image.width !== stride || image.height < count) throw new Error("Invalid morph rows");
            /*
             * Three stores base influence in column zero. Nerion converts
             * absolute targets to deltas, so only authored weights are needed.
             */
            const weights = new Float32Array(count * (stride - 1));
            for (let i = 0; i < count; ++i) {
                weights.set(image.data.subarray(i * stride + 1, (i + 1) * stride), i * (stride - 1));
            }
            put(weights);
        }
    }
    const atlases = new Map();
    for (const [i, draw] of meshes.entries()) {
        const map = draw.node.material?.lightMap;
        if (!window.__nerionHistories.has(map)) continue;
        if (!atlases.has(map)) atlases.set(map, []);
        atlases.get(map).push(i);
    }
    u(atlases.size);
    for (const [map, indices] of atlases) {
        const history = window.__nerionHistories.get(map);
        u(map.image.width, indices.length, ...indices, history.length);
        for (const frame of history) {
            f(frame.weight);
            u(frame.lights.length);
            for (const light of frame.lights) {
                u(light.resolution);
                f(...light.direction, ...light.energy, ...light.transform);
            }
        }
        reasons.add("native progressive atlas frames: " + history.length);
    }
    u(volumes.length);
    for (const { node, grid, fields } of volumes) {
        const { width, height, depth, data } = grid.image;
        if (!(data instanceof Uint8Array || data instanceof Float32Array) ||
            width * height * depth !== data.length) throw new Error("Invalid scalar volume");
        const medical = !!fields.u_data;
        const mode = medical ? (fields.u_renderstyle.value ? 2 : 3) : node.isInstancedMesh ? 1 : 0;
        u(width, height, depth, mode, medical ? 0 : fields.steps?.value ?? 100,
            +(grid.minFilter !== 1003), +(medical || !!fields.refine?.value), +(data instanceof Float32Array));
        f(fields.u_renderthreshold?.value ?? fields.threshold?.value ?? 0.5,
            fields.u_clim?.value.x ?? 0, fields.u_clim?.value.y ?? 1);
        put(data);
        const ramp = fields.u_cmdata?.value?.image;
        u(ramp?.width || 0);
        if (ramp?.width) {
            const context = new OffscreenCanvas(ramp.width, 1).getContext("2d");
            context.drawImage(ramp, 0, 0, ramp.width, 1);
            put(context.getImageData(0, 0, ramp.width, 1).data);
        }
        const count = node.isInstancedMesh ? node.count : 1;
        u(count, +!!node.isInstancedMesh);
        put(new Float32Array(node.matrixWorld.elements));
        if (node.isInstancedMesh) put(node.instanceMatrix.array.subarray(0, count * 16));
        placements += count;
        if (placements > 1048576) throw new Error("Too many volume instances");
        reasons.add("native scalar volume ray marching");
    }
    if (svg) {
        const image = new Image();
        image.src = "data:image/svg+xml;charset=utf-8," + encodeURIComponent(png);
        await image.decode();
        const context = canvas.getContext("2d");
        context.fillStyle = renderer.domElement.style.backgroundColor || "white";
        context.fillRect(0, 0, canvas.width, canvas.height);
        context.drawImage(image, 0, 0);
        png = canvas.toDataURL("image/png").split(",")[1];
    }
    /*
     * Freeze only explicit profiling runs. Measure completed frames separately
     * from serialization and readback, including the final screen pass.
     */
    if (profile && gl && !svg && !bokeh && !overlay && !camera.isArrayCamera) {
        renderer.setAnimationLoop(null);
        const start = camera.position.x;
        const eyes = volumes.map(v => v.fields.cameraPos?.value).filter(Boolean);
        window.__nerionBenchmark = { gl, render(index, moving) {
            camera.position.x = start + (moving ? 0.001 * (index + 1) : 0);
            for (const eye of eyes) eye.copy(camera.position);
            if (pattern) {
                renderer.setRenderTarget(pattern.target);
                renderer.clear();
                renderer.render(scene, camera);
                renderer.setRenderTarget(null);
                renderer.render(pattern.output, pattern.eye);
            } else {
                renderer.render(scene, camera);
            }
        } };
    }
    window.__nerionData = new Blob(parts);
    return { png, length, width: canvas.width, height: canvas.height, vertices,
        meshes: meshes.length + volumes.length, placements, lights: lights.length, textures: textures.size,
        materials: materials.size, reasons: [...reasons], api: overlay?.css ? "css3d" : svg ? "svg" : gl ? "webgl" : "webgpu" };
}

/**
 * @brief Transfer bounded blocks to disk. Keep reference pixels in a separate directory.
 */
export async function SaveScene(page, id, directory, references) {
    try {
        /*
         * Shader compilation can submit environment maps well before the first
         * model. Retry only while there is no scene to avoid advancing an animation.
         */
        if (["webgpu_compute_audio", "webaudio_visualizer", "webgl_test_wide_gamut"].includes(id)) {
            await page.evaluate(CaptureOverlay, id);
        }
        if (["css3d_molecules", "css3d_periodictable", "css3d_sprites"].includes(id)) {
            await page.evaluate(CaptureCssLayers);
        }
        await page.evaluate(InstallBlockDecoder);
        await page.evaluate(InstallAttributeReplay);
        await page.evaluate(InstallProbeReplay);
        await page.evaluate(InstallSpotReplay);
        await page.evaluate(InstallScatteringReplay);
        const profile = process.env.NXR_PROFILE_CAPTURE === "1";
        let submission = await page.evaluate(CaptureScene, profile);
        for (let i = 0; i < 6 && submission.error?.startsWith("No observed"); ++i) {
            await new Promise(resolve => setTimeout(resolve, 400));
            submission = await page.evaluate(CaptureScene, profile);
        }
        const { png, ...record } = submission;
        if (!png) return record;
        if (profile && await page.evaluate(() => !!window.__nerionBenchmark)) {
            await page.addScriptTag({ content: ProfileCompletedFrames.toString() });
            const timing = await page.evaluate(async () => {
                const { gl, render } = window.__nerionBenchmark;
                const debug = gl.getExtension("WEBGL_debug_renderer_info");
                const driver = debug && gl.getParameter(debug.UNMASKED_RENDERER_WEBGL);
                const fixed = await ProfileCompletedFrames(gl, i => render(i, false), 7, 100);
                const moving = await ProfileCompletedFrames(gl, i => render(i, true), 7, 100);
                /*
                 * Capture the last translated pose outside the timed loop.
                 */
                render(99, true);
                return { driver, fixed, moving, last: gl.canvas.toDataURL().split(",")[1] };
            });
            const { last, ...measurements } = timing;
            record.timing = measurements;
            await mkdir(join(references, "moving"), { recursive: true });
            await writeFile(join(references, "moving", id + ".png"), Buffer.from(last, "base64"));
        }
        await mkdir(directory, { recursive: true });
        await mkdir(references, { recursive: true });
        const chunks = [];
        for (let start = 0; start < record.length; start += 1024 * 1024) {
            const data = await page.evaluate(async offset => {
                const blob = window.__nerionData.slice(offset, offset + 1024 * 1024);
                return new Promise((resolve, reject) => {
                    const reader = new FileReader();
                    reader.onload = () => resolve(reader.result.split(",")[1]);
                    reader.onerror = () => reject(reader.error);
                    reader.readAsDataURL(blob);
                });
            }, start);
            chunks.push(Buffer.from(data, "base64"));
        }
        const input = Buffer.concat(chunks);
        if (input.length !== record.length) throw new Error("Truncated input");
        const reference = png === "css" ? await page.screenshot({ type: "png", timeout: 8000 }) :
            Buffer.from(png, "base64");
        await writeFile(join(references, id + ".png"), reference);
        await writeFile(join(directory, id + ".nxr"), input);
        return record;
    } catch (error) {
        return { error: String(error.message).split("\n")[0].slice(0, 300) };
    }
}
