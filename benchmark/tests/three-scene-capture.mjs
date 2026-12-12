/**
 * @file three-scene-capture.mjs
 * @brief Capture one real scene submission for cross-backend diagnostic replay.
 */

import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";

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
    events.addEventListener("observe", ({ detail: scene }) => {
        if (scene?.isWebGPURenderer || scene?.isWebGLRenderer) {
            const render = scene.render;
            scene.render = function (root, camera, ...rest) {
                const target = this.getRenderTarget();
                const result = render.call(this, root, camera, ...rest);
                if (root?.isScene && camera?.isCamera && !target &&
                    (frames.has(root) || frames.size < 32)) {
                    frames.set(root, { renderer: this, camera, target: null, direct: true });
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
function CaptureScene() {
    const reasons = new Set();
    const candidates = [];
    let room = false;
    for (const [scene, { renderer, camera, target, direct }] of window.__nerionFrames) {
        if (scene.name === "RoomEnvironment") room = true;
        if (!camera.isOrthographicCamera && !camera.isPerspectiveCamera) continue;
        // PMREM cubemap cameras have a negative vertical FOV. They render the light
        // source, not the scene seen by the example visitor.
        if (camera.isPerspectiveCamera && camera.fov <= 0) continue;
        let count = 0;
        scene.traverseVisible(node => {
            if (node.geometry?.attributes?.position && node.layers.test(camera.layers)) ++count;
        });
        if (count > 0) candidates.push({ scene, renderer, camera, count, target, direct });
    }
    if (!candidates.length) return { error: "No observed 3D scene with CPU-readable positions" };
    candidates.sort((a, b) => Number(!!b.direct) - Number(!!a.direct) ||
        Number(!!a.target) - Number(!!b.target) || b.count - a.count);
    const { scene, renderer, camera, target } = candidates[0];
    const canvas = renderer.domElement;
    if (!canvas.toDataURL || !canvas.width || !canvas.height || canvas.width * canvas.height > 4194304) {
        return { error: "No bounded readable drawing surface" };
    }
    if (target || renderer.getRenderTarget()) reasons.add("offscreen pipeline");
    if (candidates.length > 1) reasons.add("multiple scene submissions");
    if (camera.isArrayCamera || camera.view?.enabled) reasons.add("multi-viewport camera");
    if (scene.environmentNode || scene.backgroundNode) reasons.add("environment graph");
    if (renderer.shadowMap?.enabled) reasons.add("shadow pipeline");
    if (renderer.clippingPlanes?.length || renderer.localClippingEnabled) reasons.add("clipping");
    if (renderer.autoClear === false || renderer.getScissorTest?.()) reasons.add("accumulation or scissor");
    const previous = renderer.getRenderTarget();
    let png;
    try {
        if (previous) renderer.setRenderTarget(null);
        renderer.render(scene, camera);
        png = canvas.toDataURL("image/png").split(",")[1];
    } finally {
        if (previous) renderer.setRenderTarget(previous);
    }
    if (!png) return { error: "Empty renderer canvas" };

    const parts = [];
    let length = 0;
    const put = array => {
        length += array.byteLength;
        if (length > 96 * 1024 * 1024) throw new Error("Scene exceeds the 96 MiB transfer budget");
        parts.push(array);
    };
    const u = (...values) => put(new Uint32Array(values));
    const f = (...values) => put(new Float32Array(values));
    const rgb = (color, value = 0) => f(color?.r ?? value, color?.g ?? value, color?.b ?? value);
    const position = object => object.matrixWorld.elements.slice(12, 15);
    const gl = renderer.isWebGLRenderer ? renderer.getContext() : null;
    const msaa = gl ? gl.getContextAttributes()?.antialias : renderer.samples > 1;
    const clear = scene.background?.isColor ? scene.background :
        renderer.getClearColor({ copy(color) { return Object.assign(this, color); } });
    u(0x3252584e, canvas.width, canvas.height, +!!msaa, renderer.toneMapping || 0);
    f(renderer.toneMappingExposure ?? 1);
    rgb(clear);
    u(+!!camera.isOrthographicCamera);
    f(camera.near, camera.far, camera.fov || 45, camera.aspect || 1, camera.zoom,
        camera.left || 0, camera.right || 0, camera.top || 0, camera.bottom || 0);
    put(new Float32Array(camera.matrixWorld.elements));

    const fog = scene.fog;
    u(fog?.isFog ? 1 : fog?.isFogExp2 ? 2 : 0);
    rgb(fog?.color);
    f(fog?.near ?? fog?.density ?? 0, fog?.far ?? 0);
    // Only use CPU-owned source radiance or the actual observed room. Never sample
    // a browser render target to supply pixels to a native backend.
    const source = scene.environment || (scene.background?.isTexture ? scene.background : null);
    const background = source && scene.background === source;
    const hdr = source?.image;
    const roomProbe = !!source && room && source.isRenderTargetTexture;
    const panorama = !!source && [303, 304].includes(source.mapping) && hdr?.data &&
        hdr.width === 2 * hdr.height && hdr.width <= 2048 && hdr.data.length === hdr.width * hdr.height * 4 &&
        (hdr.data instanceof Uint16Array || hdr.data instanceof Float32Array);
    if (source && !roomProbe && !panorama) reasons.add("unavailable environment source");
    if (scene.background?.isTexture && !background) reasons.add("independent background texture");
    if (roomProbe) reasons.add("reconstructed room prefilter");
    u(roomProbe ? 1 : panorama ? 2 : 0, +!!scene.environment, +!!background);
    f(scene.environmentIntensity ?? 1, scene.environmentRotation?.y || 0,
        scene.backgroundIntensity ?? 1, scene.backgroundRotation?.y || 0, scene.backgroundBlurriness || 0);
    if (panorama) {
        u(hdr.width, hdr.height);
        const rgb = new Float32Array(hdr.width * hdr.height * 3);
        const values = hdr.data instanceof Uint16Array
            ? new Float16Array(hdr.data.buffer, hdr.data.byteOffset, hdr.data.length) : hdr.data;
        for (let i = 0; i < rgb.length / 3; i++) {
            const row = Math.floor(i / hdr.width);
            const start = ((source.flipY ? row : hdr.height - row - 1) * hdr.width + i % hdr.width) * 4;
            for (let c = 0; c < 3; ++c) rgb[i * 3 + c] = Math.max(0, values[start + c]);
        }
        put(rgb);
    }

    const lights = [], meshes = [], materials = new Map(), geometries = new Map();
    const table = (values, key, make) => {
        if (!values.has(key)) values.set(key, { id: values.size, ...make() });
        return values.get(key).id;
    };
    scene.traverseVisible(node => {
        if (!node.layers.test(camera.layers)) return;
        if (node.isLight) {
            const type = node.isAmbientLight ? 1 : node.isDirectionalLight ? 2 :
                node.isPointLight ? 3 : node.isHemisphereLight ? 4 : node.isSpotLight ? 5 : 0;
            if (type) lights.push({ type, node });
            else reasons.add("unsupported light");
            return;
        }
        const geometry = node.geometry;
        if (!geometry) return;
        const pos = geometry.attributes?.position;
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
            const transform = node.matrixWorld.clone();
            for (let i = 0; i < node.instanceCount; ++i) {
                if (!node.getVisibleAt(i)) continue;
                const range = node.getGeometryRangeAt(node.getGeometryIdAt(i));
                node.getMatrixAt(i, transform);
                groups.push({ ...range, materialIndex: 0, world: node.matrixWorld.clone().multiply(transform) });
            }
            reasons.add("expanded batch");
        }
        for (const group of groups) {
            const material = scene.overrideMaterial || (Array.isArray(node.material)
                ? node.material[group.materialIndex] : node.material);
            if (!material?.visible) continue;
            const start = Math.max(group.start, geometry.drawRange.start);
            let count = Math.min(group.start + group.count,
                geometry.drawRange.start + geometry.drawRange.count,
                geometry.index?.count ?? pos.count) - start;
            if (topology === 0) count -= count % 3;
            if (topology === 2) count -= count % 2;
            if (!(count > 0)) continue;
            const key = [animated ? node.uuid : geometry.uuid, topology, start, count, !!material.vertexColors].join("/");
            const gid = table(geometries, key, () => ({ geometry, topology, start, count, node, animated,
                colors: !!material.vertexColors && !!geometry.attributes.color }));
            const mid = table(materials, material, () => ({ material }));
            meshes.push({ node, gid, mid, world: group.world });
        }
    });
    if (!meshes.length) return { error: "No visible, CPU-readable primitives" };
    u(lights.length);
    for (const { type, node } of lights) {
        u(type);
        rgb(node.color);
        rgb(node.groundColor);
        f(node.intensity, ...position(node), ...(node.target ? position(node.target) : [0, 0, 0]),
            node.distance || 0, node.decay ?? 2, node.angle || 0, node.penumbra || 0);
    }

    const textures = new Map();
    let textureBytes = 0;
    const textureIndex = texture => {
        if (!texture) return 0;
        if (textures.has(texture)) return textures.get(texture).id;
        const image = texture.image;
        if (!image?.width || !image?.height || image.width * image.height > 4194304 ||
            textureBytes + image.width * image.height * 4 > 48 * 1024 * 1024 ||
            texture.isRenderTargetTexture || texture.isVideoTexture || image instanceof HTMLCanvasElement ||
            image instanceof OffscreenCanvas || texture.isCompressedTexture || image.data) {
            reasons.add("dynamic, large or compressed texture");
            return 0;
        }
        try {
            const context = new OffscreenCanvas(image.width, image.height).getContext("2d");
            context.drawImage(image, 0, 0);
            const data = context.getImageData(0, 0, image.width, image.height).data;
            textureBytes += data.length;
            if (texture.channel || texture.rotation || texture.offset.x || texture.offset.y ||
                texture.repeat.x !== 1 || texture.repeat.y !== 1) reasons.add("texture transform");
            const id = textures.size + 1;
            textures.set(texture, { id, texture, data, width: image.width, height: image.height });
            return id;
        } catch {
            reasons.add("unreadable texture");
            return 0;
        }
    };
    u(materials.size);
    for (const { material: m } of materials.values()) {
        const kind = m.isSpriteMaterial || m.isSpriteNodeMaterial ? 5 :
            m.isMeshNormalMaterial ? 4 : m.isMeshStandardMaterial ? 3 :
            m.isMeshPhongMaterial ? 2 : m.isMeshLambertMaterial ? 1 : 0;
        if (!kind && !m.isMeshBasicMaterial && !m.isLineBasicMaterial && !m.isPointsMaterial) {
            reasons.add("custom material");
        }
        if (m.isNodeMaterial || m.isShaderMaterial) reasons.add("shader graph");
        if (m.blending !== 1 || m.alphaHash || m.alphaToCoverage || m.polygonOffset) reasons.add("raster state");
        if (m.envMap || m.matcap || m.aoMap || m.lightMap || m.bumpMap || m.displacementMap ||
            m.emissiveMap || m.alphaMap || m.specularMap || m.clearcoat || m.sheen || m.iridescence ||
            m.anisotropy || m.transmissionMap || m.flatShading) reasons.add("extended material");
        u(kind, m.side, +!!m.transparent, +!!m.depthTest, +!!m.depthWrite, +!!m.wireframe,
            +!!m.sizeAttenuation, textureIndex(m.map), textureIndex(m.normalMap),
            textureIndex(m.roughnessMap), textureIndex(m.metalnessMap));
        rgb(m.color, 1);
        rgb(m.emissive);
        rgb(m.specular);
        f(m.opacity, m.alphaTest || 0, m.shininess ?? 30, m.metalness || 0, m.roughness ?? 1,
            m.emissiveIntensity ?? 1, m.normalScale?.x ?? 1, m.normalScale?.y ?? 1,
            m.transmission || 0, m.ior ?? 1.5, m.thickness || 0, kind === 5 ? m.rotation || 0 : m.size || 1);
    }
    u(textures.size);
    for (const { texture, data, width, height } of textures.values()) {
        u(width, height, +(texture.colorSpace === "srgb"), +!!texture.flipY,
            texture.wrapS, texture.wrapT, texture.magFilter, texture.minFilter);
        put(data);
    }
    u(geometries.size);
    let vertices = 0;
    for (const { geometry, topology, start, count, node, animated, colors } of geometries.values()) {
        const readable = attribute => {
            if (!attribute || attribute.array || !window.__nerionUploaded.has(attribute)) return attribute;
            reasons.add("retained upload data");
            return Object.assign(Object.create(attribute), { array: window.__nerionUploaded.get(attribute) });
        };
        const { position, normal, uv, color } = Object.fromEntries(
            Object.entries(geometry.attributes).map(([key, attribute]) => [key, readable(attribute)]));
        const size = position.count;
        vertices += size;
        if (vertices > 3200000 || count > 12000000) throw new Error("Geometry exceeds replay budget");
        u(topology, size, count, +colors);
        const stream = new Float32Array(size * (colors ? 12 : 8));
        let offset = 0;
        const v = node.position.clone();
        for (let i = 0; i < size; i++) {
            if (animated && node.getVertexPosition) node.getVertexPosition(i, v);
            else v.fromBufferAttribute(position, i);
            stream[offset++] = v.x;
            stream[offset++] = v.y;
            stream[offset++] = v.z;
            stream[offset++] = uv?.getX(i) ?? 0;
            stream[offset++] = uv?.getY(i) ?? 0;
            stream[offset++] = normal?.getX(i) ?? 0;
            stream[offset++] = normal?.getY(i) ?? 0;
            stream[offset++] = normal?.getZ(i) ?? 1;
            if (colors) {
                stream[offset++] = color.getX(i);
                stream[offset++] = color.getY(i);
                stream[offset++] = color.getZ(i);
                stream[offset++] = color.itemSize > 3 ? color.getW(i) : 1;
            }
        }
        put(stream);
        const order = new Uint32Array(count);
        const index = readable(geometry.index);
        for (let i = 0; i < count; i++) order[i] = index?.getX(start + i) ?? start + i;
        put(order);
    }

    u(meshes.length);
    let placements = 0;
    for (const { node, gid, mid, world } of meshes) {
        const count = node.isInstancedMesh ? node.count : 1;
        placements += count;
        if (placements > 250000) throw new Error("Too many instances");
        u(gid, mid, count, +!!node.instanceColor);
        const transform = world || node.matrixWorld.clone();
        if (node.isInstancedMesh && count === 1) {
            transform.multiply(transform.clone().fromArray(node.instanceMatrix.array));
        }
        put(new Float32Array(transform.elements));
        if (node.isInstancedMesh && count > 1) {
            put(new Float32Array(node.instanceMatrix.array.subarray(0, count * 16)));
        }
        if (node.instanceColor) put(new Float32Array(node.instanceColor.array.subarray(0, count * 3)));
    }
    window.__nerionData = new Blob(parts);
    return { png, length, width: canvas.width, height: canvas.height, vertices,
        meshes: meshes.length, placements, lights: lights.length, textures: textures.size,
        materials: materials.size, reasons: [...reasons], api: gl ? "webgl" : "webgpu" };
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
        let submission = await page.evaluate(CaptureScene);
        for (let i = 0; i < 6 && submission.error?.startsWith("No observed"); ++i) {
            await new Promise(resolve => setTimeout(resolve, 400));
            submission = await page.evaluate(CaptureScene);
        }
        const { png, ...record } = submission;
        if (!png) return record;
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
        await writeFile(join(references, id + ".png"), Buffer.from(png, "base64"));
        await writeFile(join(directory, id + ".nxr"), input);
        return record;
    } catch (error) {
        return { error: String(error.message).split("\n")[0].slice(0, 300) };
    }
}
