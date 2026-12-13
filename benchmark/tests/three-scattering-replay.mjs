/**
 * @file three-scattering-replay.mjs
 * @brief Evaluate thickness-dependent forward scattering for a frozen Phong draw.
 * @details Reconstruct only the additional scattering lobe in mesh UV space.
 * Native backends evaluate Phong shading, visibility and display conversion.
 */
export function InstallScatteringReplay() {
    window.__nerionScattering = (node, scene, camera, reasons) => {
        const shader = node.material;
        const u = shader?.uniforms;
        const image = u?.thicknessMap?.value?.image;
        if (!u?.thicknessPower || !u.thicknessDistortion || !u.thicknessColor ||
            !u.thicknessScale || !u.thicknessAmbient || !u.thicknessAttenuation ||
            !shader.fragmentShader?.includes("RE_Direct_Scattering") || !image?.width ||
            node.isSkinnedMesh || node.isInstancedMesh || camera.isOrthographicCamera) return;
        const { position, normal, uv } = node.geometry.attributes;
        const { index } = node.geometry;
        if (!normal || !uv || position.count > 600000) return;
        const vector = () => camera.position.clone().setScalar(0);
        const lights = [];
        scene.traverseVisible(light => {
            if (!light.layers.test(camera.layers) || !(light.isDirectionalLight || light.isPointLight)) return;
            const source = light.getWorldPosition(vector());
            if (light.isDirectionalLight) source.sub(light.target.getWorldPosition(vector())).normalize();
            lights.push({ source, parallel: light.isDirectionalLight, limit: light.distance,
                decay: light.decay, color: light.color.toArray().map(c => c*light.intensity) });
        });
        if (!lights.length || lights.length > 8) return;
        const width = Math.min(image.width, 1024), height = Math.min(image.height, 1024);
        const ctx = new OffscreenCanvas(width, height).getContext("2d");
        ctx.drawImage(image, 0, 0, width, height);
        const texels = ctx.getImageData(0, 0, width, height).data;
        const values = new Float16Array(width*height*4);
        const eye = camera.getWorldPosition(vector()), view = vector(), ray = vector();
        const p = vector(), n = vector(), h = vector();
        const basis = node.matrixWorld.clone().invert().transpose();
        const tint = u.thicknessColor.value.toArray();
        const vertices = Array.from({ length: 3 }, () => ({ p: vector(), n: vector() }));
        const count = index?.count ?? position.count;
        let budget = 32*1024*1024;
        /*
         * Walk only covered texels. Reject pathological charts with large
         * overlap rather than letting a malformed mesh stall the audit.
         */
        for (let i = 0; i+2 < count; i += 3) {
            for (let j = 0; j < 3; ++j) {
                const k = index ? index.getX(i+j) : i+j;
                const v = vertices[j];
                v.x = uv.getX(k)*width-0.5;
                v.y = uv.getY(k)*height-0.5;
                v.p.fromBufferAttribute(position,k).applyMatrix4(node.matrixWorld);
                v.n.fromBufferAttribute(normal,k).transformDirection(basis);
            }
            const [a,b,c] = vertices;
            const det = (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);
            if (Math.abs(det) < 1e-9) continue;
            const x0 = Math.max(0, Math.ceil(Math.min(a.x,b.x,c.x)));
            const x1 = Math.min(width-1, Math.floor(Math.max(a.x,b.x,c.x)));
            const y0 = Math.max(0, Math.ceil(Math.min(a.y,b.y,c.y)));
            const y1 = Math.min(height-1, Math.floor(Math.max(a.y,b.y,c.y)));
            if (x1 < x0 || y1 < y0) continue;
            budget -= (x1-x0+1)*(y1-y0+1);
            if (budget < 0) return;
            for (let y = y0; y <= y1; ++y) {
                const row = u.thicknessMap.value.flipY ? height-1-y : y;
                for (let x = x0; x <= x1; ++x) {
                    const s = ((x-a.x)*(c.y-a.y)-(y-a.y)*(c.x-a.x))/det;
                    const t = ((y-a.y)*(b.x-a.x)-(x-a.x)*(b.y-a.y))/det;
                    if (s < 0 || t < 0 || s+t > 1) continue;
                    p.copy(a.p).multiplyScalar(1-s-t).addScaledVector(b.p,s).addScaledVector(c.p,t);
                    n.copy(a.n).multiplyScalar(1-s-t).addScaledVector(b.n,s).addScaledVector(c.n,t).normalize();
                    view.subVectors(eye,p).normalize();
                    const k = 4*(y*width+x);
                    const thickness = texels[4*(row*width+x)]/255 * u.thicknessAttenuation.value;
                    values.fill(0,k,k+3);
                    for (const light of lights) {
                        ray.copy(light.source);
                        let falloff = 1;
                        if (!light.parallel) {
                            ray.sub(p);
                            const d = ray.length();
                            if (light.limit && d >= light.limit) continue;
                            ray.normalize();
                            falloff = (light.limit ? (1-(d/light.limit)**4)**2 : 1) / Math.max(0.01,d**light.decay);
                        }
                        /*
                         * Back lighting follows the reversed, normal-distorted
                         * incident direction. Keep the ambient scattering term
                         * separate from the scene's Phong ambient light.
                         */
                        h.copy(ray).addScaledVector(n,u.thicknessDistortion.value).normalize();
                        const lobe = Math.max(0,-view.dot(h)) ** u.thicknessPower.value;
                        const gain = thickness*falloff*(u.thicknessAmbient.value + u.thicknessScale.value*lobe);
                        for (let j = 0; j < 3; ++j) values[k+j] += tint[j]*gain*light.color[j];
                    }
                    values[k+3] = 1;
                }
            }
        }
        /*
         * Bilinear taps near seams may land just outside a chart. Extend
         * coverage by one texel using the alpha lane as a validity mask.
         * A padded texel must not propagate into another chart.
         */
        for (let y = 0; y < height; ++y) {
            for (let x = 0; x < width; ++x) {
                const k = 4*(y*width+x);
                if (values[k+3]) continue;
                let samples = 0;
                for (let j = Math.max(0,y-1); j <= Math.min(height-1,y+1); ++j) {
                    for (let i = Math.max(0,x-1); i <= Math.min(width-1,x+1); ++i) {
                        const offset = 4*(j*width+i);
                        if (!values[offset+3]) continue;
                        for (let c = 0; c < 3; ++c) values[k+c] += values[offset+c];
                        ++samples;
                    }
                }
                if (samples) for (let c = 0; c < 3; ++c) values[k+c] /= samples;
            }
        }
        const rgb = color => ({ r: color.x ?? color.r, g: color.y ?? color.g, b: color.z ?? color.b });
        const material = { isMeshPhongMaterial: true, color: rgb(u.diffuse.value), visible: true,
            specular: rgb(u.specular.value), shininess: u.shininess.value, side: shader.side,
            opacity: shader.opacity, depthTest: shader.depthTest, depthWrite: shader.depthWrite,
            blending: shader.blending, emissive: { r: 1, g: 1, b: 1 }, emissiveIntensity: 1,
            emissiveMap: { uuid: node.uuid + "-scatter", format: 1023, type: 1016,
                wrapS: 1001, wrapT: 1001, magFilter: 1006, minFilter: 1006,
                image: { width, height, data: new Uint16Array(values.buffer) } } };
        reasons.add("static UV thickness scattering");
        return Object.assign(Object.create(node), { material });
    };
}
