/**
 * @file three-scene-probe.mjs
 * @brief Inspect the submitted scene and measure one replay omission at a time.
 * @details Only used by the audit runner. No image from the native renderer
 * enters the page. All interventions are synchronous and the page is discarded.
 */
import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";

/**
 * @brief Mirror the selection in CaptureScene and record actual bound resources.
 * @details A second unmodified draw and a restoration draw expose time drift,
 * feedback buffers and recompilation, which can invalidate an intervention.
 */
async function Inspect() {
    const frames = [];
    for (const [scene, entry] of window.__nerionFrames) {
        const { camera } = entry;
        if (!(camera.isOrthographicCamera || camera.isPerspectiveCamera && camera.fov > 0)) continue;
        let draws = 0;
        scene.traverseVisible(n => {
            if (n.geometry?.attributes?.position && n.layers.test(camera.layers)) ++draws;
        });
        if (draws || scene.background?.isTexture || scene.backgroundNode) frames.push({ scene, ...entry, draws });
    }
    frames.sort((a,b) => Number(!!b.direct) - Number(!!a.direct) ||
        Number(!!a.target) - Number(!!b.target) || b.draws - a.draws);
    if (!frames.length) return { error: "No observed submission" };
    const { scene, camera, renderer, draws, target } = frames[0];
    const lib = await import("three").catch(() => null);
    const result = {
        draws, submissions: frames.length, offscreen: !!target, camera: camera.type,
        views: camera.cameras?.length, viewOffset: !!camera.view?.enabled,
        environment: scene.environment?.constructor.name, background: scene.background?.constructor.name,
        fog: scene.fog?.type, tone: renderer.toneMapping, space: renderer.outputColorSpace,
        samples: renderer.getContext?.()?.getContextAttributes?.()?.antialias ?? renderer.samples,
        lights: {}, materials: {}, features: {}, tests: [], failures: [],
    };
    const count = (group, name) => { group[name] = (group[name] || 0) + 1; };
    const changes = new Map();
    const record = (key, apply) => {
        count(result.features, key);
        if (!changes.has(key)) changes.set(key, []);
        if (apply) changes.get(key).push(apply);
    };
    const change = (key, obj, field, value) => {
        const saved = obj[field];
        record(key, () => {
            obj[field] = value;
            if (obj.isMaterial) obj.needsUpdate = true;
            return () => {
                obj[field] = saved;
                if (obj.isMaterial) obj.needsUpdate = true;
            };
        });
    };
    if (scene.environment) change("environment", scene, "environment", null);
    if (scene.background?.isTexture) change("background", scene, "background", null);
    for (const key of ["environmentNode", "backgroundNode", "fogNode"]) {
        if (scene[key]) change(key, scene, key, null);
    }
    if (renderer.clippingPlanes?.length) change("clipping", renderer, "clippingPlanes", []);
    if (renderer.localClippingEnabled) change("clipping", renderer, "localClippingEnabled", false);
    if (renderer.getScissorTest?.()) {
        record("scissor", () => {
            renderer.setScissorTest(false);
            return () => renderer.setScissorTest(true);
        });
    }
    const materials = new Set(), textures = new Set();
    let bytes = 0;
    scene.traverseVisible(n => {
        if (!n.layers.test(camera.layers)) return;
        if (n.isLight) {
            count(result.lights, n.type);
            if (n.castShadow && renderer.shadowMap?.enabled) change("shadow", n, "castShadow", false);
            if (!(n.isAmbientLight || n.isHemisphereLight || n.isDirectionalLight || n.isSpotLight ||
                n.isPointLight)) change("light", n, "visible", false);
            if (n.map) change("lightMapProjection", n, "map", null);
        }
        if (!n.geometry?.attributes?.position) return;
        if (n.isInstancedMesh && n.morphTexture) record("instanceMorph");
        if (n.isSkinnedMesh) record("skinning");
        if (n.morphTargetInfluences?.some(Boolean)) record("morph");
        if (n.isInstancedBufferGeometry || n.geometry.isInstancedBufferGeometry) record("attributes");
        if (n.isSprite && (n.center.x !== 0.5 || n.center.y !== 0.5)) record("spriteCenter");
        if (n.renderOrder) change("renderOrder", n, "renderOrder", 0);
        const mat = scene.overrideMaterial || n.material;
        if (Array.isArray(mat)) {
            for (const m of mat) if (m?.visible) materials.add(m);
        } else if (mat?.visible) {
            materials.add(mat);
            /*
             * ShaderMaterial falls through to the unlit mesh in the replay.
             * Reflector.onBeforeRender depends on shader uniforms, so detach
             * that callback only for the duration of this draw.
             */
            if (lib && !scene.overrideMaterial && n.isMesh && (mat.isShaderMaterial ||
                mat.isNodeMaterial && !mat.isMeshStandardMaterial && !mat.isMeshPhongMaterial &&
                !mat.isMeshLambertMaterial && !mat.isMeshNormalMaterial && !mat.isMeshBasicMaterial)) {
                record("shader", () => {
                    const before = n.onBeforeRender;
                    n.onBeforeRender = () => {};
                    n.material = new lib.MeshBasicMaterial({
                        color: mat.color ?? 0xffffff, side: mat.side, transparent: mat.transparent,
                        opacity: mat.opacity, depthTest: mat.depthTest, depthWrite: mat.depthWrite,
                        vertexColors: !!mat.vertexColors, wireframe: !!mat.wireframe,
                    });
                    return () => {
                        n.material.dispose();
                        n.material = mat;
                        n.onBeforeRender = before;
                    };
                });
            }
        }
    });
    for (const m of materials) {
        count(result.materials, m.type);
        for (const key of ["envMap","aoMap","emissiveMap","lightMap","alphaMap","bumpMap","specularMap",
            "matcap","displacementMap","transmissionMap","gradientMap","thicknessMap"]) {
            if (m[key]) change(key, m, key, null);
        }
        for (const key of ["clearcoat","sheen","iridescence","anisotropy","dispersion","polygonOffset",
            "alphaHash","alphaToCoverage","flatShading","dithering","premultipliedAlpha"]) {
            if (m[key]) change(key, m, key, typeof m[key] === "boolean" ? false : 0);
        }
        if (m.normalMap && m.normalMapType === 1) change("objectNormal", m, "normalMapType", 0);
        if (m.blending !== 1) change("blending", m, "blending", 1);
        if (m.isLineDashedMaterial && lib) change("dash", m, "gapSize", 0);
        if (Object.hasOwn(m, "onBeforeCompile") && lib) {
            change("compile", m, "onBeforeCompile", lib.Material.prototype.onBeforeCompile);
        }
        for (const key of Object.keys(m)) {
            if (key.endsWith("Node") && m[key]?.isNode) record(key);
        }
        for (const key of ["map","normalMap","roughnessMap","metalnessMap"]) {
            const tex = m[key];
            if (!tex) continue;
            const image = tex.image;
            const size = image?.width * image?.height * 4;
            if (!textures.has(tex) && (!size || size > 16777216 || size + bytes > 50331648 ||
                tex.isRenderTargetTexture || tex.isVideoTexture || image instanceof HTMLCanvasElement ||
                image instanceof OffscreenCanvas || tex.isCompressedTexture || image.data)) {
                record(tex.constructor.name + "." + key);
                change("missingMap", m, key, null);
            } else {
                if (textures.has(tex)) continue;
                textures.add(tex);
                bytes += size;
                if (tex.channel) change("uvChannel", tex, "channel", 0);
                if (tex.anisotropy > 1) change("filter", tex, "anisotropy", 1);
                if (tex.rotation || tex.offset.x || tex.offset.y || tex.repeat.x !== 1 || tex.repeat.y !== 1) {
                    const offset = tex.offset.clone(), repeat = tex.repeat.clone(), rotation = tex.rotation;
                    record("uv", () => {
                        tex.rotation = 0;
                        tex.offset.set(0,0);
                        tex.repeat.set(1,1);
                        return () => {
                            tex.rotation = rotation;
                            tex.offset.copy(offset);
                            tex.repeat.copy(repeat);
                        };
                    });
                }
            }
        }
    }
    const tests = [...changes].filter(([, actions]) => actions.length && actions.length < 2048);
    if (!tests.length || draws > 8000 || !renderer.domElement.toDataURL) return result;
    const images = {};
    const render = key => {
        renderer.render(scene, camera);
        images[key] = renderer.domElement.toDataURL("image/png").split(",")[1];
    };
    if (renderer.getRenderTarget()) renderer.setRenderTarget(null);
    render("base");
    render("control");
    for (const [key, actions] of tests.slice(0,12)) {
        const undo = [];
        try {
            for (const apply of actions) undo.push(apply());
            render(key);
            result.tests.push(key);
        } catch (error) {
            result.failures.push(key + " " + String(error).slice(0,120));
        } finally {
            for (const restore of undo.reverse()) restore();
        }
    }
    render("restored");
    return { ...result, images };
}

/**
 * @brief Store lossless controls separately so measuring them cannot affect the scene.
 */
export async function ProbeScene(page, id, folder) {
    const { images, ...record } = await page.evaluate(Inspect);
    if (images) {
        const path = join(folder, id);
        await mkdir(path, { recursive: true });
        for (const [name, data] of Object.entries(images)) {
            if (data && /^[a-zA-Z0-9_]+$/.test(name)) {
                await writeFile(join(path, name + ".png"), Buffer.from(data, "base64"));
            }
        }
    }
    return record;
}
