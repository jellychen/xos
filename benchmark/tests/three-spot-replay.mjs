/**
 * @file three-spot-replay.mjs
 * @brief Compile a single projected Lambert light into independent material UV sets.
 * @details Only source texture data and the submitted light transforms are used.
 * The native rasterizer evaluates the cone, visibility, shadows and output transform.
 */
export function InstallSpotReplay() {
    window.__nerionSpot = (scene, camera, attribute, reasons) => {
        const lights = [], meshes = [];
        scene.traverseVisible(node => {
            if (!node.layers.test(camera.layers)) return;
            if (node.isLight) lights.push(node);
            if (node.isMesh) meshes.push(node);
        });
        const spots = lights.filter(light => light.isSpotLight);
        const hemispheres = new Set(lights.filter(light => light.isHemisphereLight));
        const spot = spots[0];
        /*
         * Factoring a cookie into albedo would also tint other direct lights.
         * Restrict the transformation to a single mapped source and diffuse
         * receivers with unused UV sets. Leave unsupported scenes untouched.
         */
        if (spots.length !== 1 || lights.length !== 1 + hemispheres.size ||
            !spot.map?.image?.width || !spot.castShadow || !spot.shadow?.matrix ||
            scene.overrideMaterial || !meshes.length || meshes.some(node => {
                const m = node.material;
                return !m.isMeshLambertMaterial || m.map || m.emissiveMap || m.normalMap ||
                    m.lightMap || m.aoMap || m.bumpMap || m.displacementMap || m.alphaMap ||
                    m.vertexColors || m.emissive.getHex() || m.transparent || m.side ||
                    node.isSkinnedMesh || node.isInstancedMesh || node.morphTargetInfluences ||
                    !node.geometry.attributes.normal;
            })) return;

        const draws = new Map();
        const vector = () => camera.position.clone().setScalar(0);
        const sky = [...hemispheres].map(light => ({
            axis: light.getWorldPosition(vector()).normalize(),
            upper: light.color.toArray(), lower: light.groundColor.toArray(),
            weight: light.intensity / Math.PI
        }));
        for (const node of meshes) {
            let source = node.geometry;
            /*
             * Subdivide the canonical two-triangle plane before perspective
             * division. Interpolation on a single quad distorts the cookie.
             */
            if (source.isPlaneGeometry || source.type === "PlaneGeometry") {
                const { width, height } = source.parameters;
                if (source.attributes.position.count !== 4 || !width || !height) return;
                const pos = source.attributes.position;
                for (let i = 0; i < 4; ++i) {
                    if (pos.getX(i) !== Math.fround((i&1 ? 0.5 : -0.5)*width) ||
                        pos.getY(i) !== Math.fround((i&2 ? -0.5 : 0.5)*height) || pos.getZ(i)) return;
                }
                source = new source.constructor(width, height, 128, 128);
            }
            const { position, normal } = source.attributes;
            const uv = new Float32Array(position.count*2);
            const uv1 = new Float32Array(position.count*2);
            const p = vector(), n = vector();
            const inverseTranspose = node.matrixWorld.clone().invert().transpose();
            const material = Object.create(node.material);
            material.map = spot.map;
            /*
             * Keep the hemisphere term outside the projected light. A linear
             * strip interpolates the two pole irradiances using the second UV.
             */
            const poles = new Float16Array(8);
            const color = material.color.toArray();
            for (const light of sky) {
                if (light.axis.dot(sky[0].axis) < 0.999999) return;
                for (let c = 0; c < 3; ++c) {
                    poles[c]   += color[c]*light.lower[c]*light.weight;
                    poles[c+4] += color[c]*light.upper[c]*light.weight;
                }
            }
            poles[3] = poles[7] = 1;
            for (let i = 0; i < position.count; ++i) {
                p.fromBufferAttribute(position, i).applyMatrix4(node.matrixWorld).applyMatrix4(spot.shadow.matrix);
                if (!Number.isFinite(p.x + p.y)) return;
                uv[2*i] = p.x;
                uv[2*i+1] = p.y;
                if (sky.length) {
                    n.fromBufferAttribute(normal, i).transformDirection(inverseTranspose);
                    uv1[2*i] = 0.5 + 0.25*n.dot(sky[0].axis);
                    uv1[2*i+1] = 0.5;
                }
            }
            if (sky.length) {
                material.emissive = { r: 1, g: 1, b: 1 };
                material.emissiveIntensity = 1;
                material.emissiveMap = { uuid: node.uuid + "-poles", format: 1023, type: 1016,
                    wrapS: 1001, wrapT: 1001, magFilter: 1006, minFilter: 1006,
                    channel: 1, matrix: spot.map.matrix, matrixAutoUpdate: false,
                    image: { width: 2, height: 1, data: new Uint16Array(poles.buffer) } };
            }
            const geometry = Object.create(source);
            geometry.uuid = node.uuid + "-projected";
            geometry.attributes = { ...source.attributes, uv: attribute(uv, 2), uv1: attribute(uv1, 2) };
            draws.set(node, Object.assign(Object.create(node), { material, geometry }));
        }
        reasons.add("static projected Lambert light");
        return { draws, hemispheres };
    };
}
