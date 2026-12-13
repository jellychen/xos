/**
 * @file three-probe-replay.mjs
 * @brief Rebuild one diffuse bounce for static probe-grid submissions.
 * @details Trace source geometry independently of the browser's render targets.
 * Only the indirect diffuse term is baked. Each backend still rasterizes the
 * original surfaces, lights, shadows, specular response and display transform.
 */
export function InstallProbeReplay() {
    window.__nerionProbes = (scene, camera, attribute, reasons) => {
        const grids = [], lights = [], meshes = [];
        scene.traverseVisible(node => {
            if (!node.layers.test(camera.layers)) return;
            if (node.isLightProbeGrid) grids.push(node);
            else if (node.isLight) lights.push(node);
            else if (node.isMesh) meshes.push(node);
        });
        if (!grids.length || grids.length > 4 || !lights.length || !meshes.length ||
            grids.some(g => !g.texture || g.resolution.x*g.resolution.y*g.resolution.z > 512)) return;
        /*
         * Decline unsupported receivers rather than painting only a subset
         * of the room. Face charts require unmodified unit primitive UVs.
         */
        if (meshes.length > 32 || lights.length > 4 ||
            lights.some(light => !light.isPointLight) || meshes.some(node => {
                const m = node.material, g = node.geometry;
                return !m.isMeshStandardMaterial || m.transparent || m.map || m.emissiveMap ||
                    m.emissive.getHex() || m.side > 1 || node.isInstancedMesh ||
                    !g.index || !g.attributes.uv || g.index.count > 24576 ||
                    !["PlaneGeometry", "BoxGeometry", "SphereGeometry",
                        "CylinderGeometry", "ConeGeometry", "TorusKnotGeometry"].includes(g.type);
            })) return;

        const vector = () => camera.position.clone().set(0, 0, 0);
        const sources = lights.map(light => ({
            position: light.getWorldPosition(vector()), rgb: light.color.toArray(),
            intensity: light.intensity, decay: light.decay, limit: light.distance, shadows: light.castShadow
        }));
        const point = vector(), normal = vector(), direction = vector(), delta = vector();
        const triangles = [];
        const charts = new Map();
        for (const node of meshes) {
            const geometry = node.geometry;
            const { position, uv, normal: normals } = geometry.attributes;
            const corners = [];
            const box = geometry.type === "BoxGeometry";
            const layout = new Float32Array(uv.count * 2);
            const tile = 64;
            const capped = geometry.type === "CylinderGeometry" || geometry.type === "ConeGeometry";
            const width = box || capped ? tile*3 : tile, height = box ? tile*2 : tile;
            const chart = { width, height, layout, triangles: [], albedo: node.material.color.toArray().map(c => c*(1-node.material.metalness)) };
            charts.set(node, chart);
            /*
             * Box faces overlap in the source UV set. Give each side a
             * private rectangle, inset by half a texel to prevent leaks.
             */
            for (let i = 0; i < position.count; ++i) {
                const p = vector().fromBufferAttribute(position, i).applyMatrix4(node.matrixWorld);
                const n = vector().fromBufferAttribute(normals, i).transformDirection(node.matrixWorld);
                if (node.material.side === 1) n.negate();
                const axis = normals.getX(i) ? 0 : normals.getY(i) ? 1 : 2;
                const face = box ? axis*2 + Number(normals.getComponent(i, axis) < 0) :
                    capped && Math.abs(normals.getY(i)) === 1 ? (normals.getY(i) > 0 ? 1 : 2) : 0;
                const x = face%3*tile + uv.getX(i)*(tile-1);
                const y = Math.floor(face/3)*tile + uv.getY(i)*(tile-1);
                layout[2*i] = (x+0.5)/width;
                layout[2*i+1] = (y+0.5)/height;
                corners.push({ p, n, x, y });
            }
            for (let i = 0; i < geometry.index.count; i += 3) {
                const a = corners[geometry.index.getX(i)], b = corners[geometry.index.getX(i+1)];
                const c = corners[geometry.index.getX(i+2)];
                const tri = { a, b, c, albedo: chart.albedo, caster: node.castShadow,
                    back: node.material.side === 1,
                    alpha2: Math.max(0.0525, node.material.roughness) ** 4,
                    center: a.p.clone().add(b.p).add(c.p).multiplyScalar(1/3) };
                triangles.push(tri);
                chart.triangles.push(tri);
            }
        }

        /*
         * Split along the longest axis. Shadow rays can skip subtrees
         * containing only receivers, which include most enclosure walls.
         */
        function Build(items) {
            const low = vector().setScalar(Infinity), high = vector().setScalar(-Infinity);
            for (const { a,b,c } of items) {
                low.min(a.p).min(b.p).min(c.p);
                high.max(a.p).max(b.p).max(c.p);
            }
            const node = { low, high, caster: items.some(t => t.caster) };
            if (items.length <= 6) return { ...node, items };
            const span = high.clone().sub(low);
            const axis = span.x >= span.y && span.x >= span.z ? "x" : span.y >= span.z ? "y" : "z";
            items.sort((a,b) => a.center[axis] - b.center[axis]);
            const mid = items.length >> 1;
            return { ...node, left: Build(items.slice(0, mid)), right: Build(items.slice(mid)) };
        }
        const root = Build(triangles);
        const ab = vector(), ac = vector(), cross = vector(), local = vector(), inverse = vector();
        let hit, distance, u, v;
        function Trace(origin, ray, limit, shadow) {
            inverse.set(1/ray.x, 1/ray.y, 1/ray.z);
            distance = limit;
            hit = null;
            Visit(root, origin, ray, shadow);
            return hit;
        }

        /**
         * @brief Intersect one-sided diffuse receivers or double-sided blockers.
         */
        function Visit(node, origin, ray, shadow) {
            if (shadow && (!node.caster || hit)) return;
            let near = 0, far = distance;
            for (let i = 0; i < 3; ++i) {
                const d = inverse.getComponent(i), o = origin.getComponent(i);
                const lo = node.low.getComponent(i), hi = node.high.getComponent(i);
                if (!Number.isFinite(d)) {
                    if (o < lo || o > hi) return;
                    continue;
                }
                const a = (lo-o)*d, b = (hi-o)*d;
                near = Math.max(near, Math.min(a,b));
                far = Math.min(far, Math.max(a,b));
                if (far < near) return;
            }
            if (!node.items) {
                Visit(node.left, origin, ray, shadow);
                Visit(node.right, origin, ray, shadow);
                return;
            }
            for (const tri of node.items) {
                if (shadow && !tri.caster) continue;
                ab.subVectors(tri.b.p, tri.a.p);
                ac.subVectors(tri.c.p, tri.a.p);
                cross.crossVectors(ray, ac);
                const det = ab.dot(cross);
                if ((shadow ? Math.abs(det) : tri.back ? -det : det) < 1e-10) continue;
                local.subVectors(origin, tri.a.p);
                const s = local.dot(cross)/det;
                if (s < 0 || s > 1) continue;
                cross.crossVectors(local, ab);
                const t = ray.dot(cross)/det;
                if (t < 0 || t+s > 1) continue;
                const depth = ac.dot(cross)/det;
                if (depth <= 1e-5 || depth >= distance) continue;
                hit = tri;
                if (shadow) return;
                distance = depth;
                u = s;
                v = t;
            }
        }

        /*
         * The normalized cosine-convolved L2 kernel is
         * 1 + 2t + 5(3t²-1)/8 where t = dot(ray,normal).
         * Store its nine polynomial coefficients in each probe.
         */
        const extent = 32;
        let solidAngle = 0;
        const rays = Array.from({ length: 6*extent*extent }, (_, i) => {
            const face = Math.floor(i/(extent*extent));
            const axis = face >> 1;
            const ray = vector().setComponent(axis, face & 1 ? -1 : 1);
            ray.setComponent((axis+1)%3, (2*(i%extent)+1)/extent-1);
            ray.setComponent((axis+2)%3, (2*(Math.floor(i/extent)%extent)+1)/extent-1);
            /*
             * Near the corners a cube texel spans less solid angle.
             * Normalize the quadrature over the entire sphere.
             */
            const area = ray.length() ** -3;
            solidAngle += area;
            const { x,y,z } = ray.normalize();
            return { ray, area, weights: [0.375+1.875*z*z, 2*x, 2*y, 2*z,
                1.875*(x*x-z*z), 1.875*(y*y-z*z), 3.75*x*y, 3.75*y*z, 3.75*x*z] };
        });
        function Bake(grid) {
            const { x: nx, y: ny, z: nz } = grid.resolution;
            const coefficients = new Float32Array(nx*ny*nz*27);
            const origin = vector();
            for (let i = 0; i < nx*ny*nz; ++i) {
                grid.getProbePosition(i%nx, Math.floor(i/nx)%ny, Math.floor(i/(nx*ny)), origin);
                for (const { ray, weights, area } of rays) {
                    const tri = Trace(origin, ray, Infinity, false);
                    if (!tri) continue;
                    point.copy(origin).addScaledVector(ray, distance);
                    normal.copy(tri.a.n).multiplyScalar(1-u-v)
                        .addScaledVector(tri.b.n,u).addScaledVector(tri.c.n,v).normalize();
                    for (const light of sources) {
                        direction.subVectors(light.position, point);
                        const length = direction.length();
                        if (length < 1e-6 || (light.limit && light.limit <= length)) continue;
                        direction.multiplyScalar(1/length);
                        const cosine = normal.dot(direction);
                        if (cosine <= 0 || (light.shadows && Trace(point, direction, length, true))) continue;
                        const cutoff = light.limit ? (1-(length/light.limit)**4)**2 : 1;
                        /*
                         * Split the arriving flux between dielectric reflection
                         * and Lambert diffuse response before projecting into SH.
                         */
                        const half = delta.subVectors(direction, ray).normalize();
                        const vh = Math.max(0, -ray.dot(half));
                        const nh = Math.max(0, normal.dot(half));
                        const nv = Math.max(0, -normal.dot(ray));
                        const fresnel = 0.04 + 0.96 * (1-vh)**5;
                        const distribution = tri.alpha2 / ((tri.alpha2-1)*nh*nh+1)**2;
                        const smith = t => Math.sqrt(tri.alpha2 + (1-tri.alpha2)*t*t);
                        const specular = fresnel * distribution * 0.5 /
                            Math.max(1e-6, cosine*smith(nv) + nv*smith(cosine));
                        const gain = cosine * light.intensity * cutoff * area /
                            (Math.max(0.01, length**light.decay) * Math.PI * solidAngle);
                        for (let c = 0; c < 3; ++c) {
                            const radiance = gain * (tri.albedo[c]*(1-fresnel) + specular) * light.rgb[c];
                            for (let j = 0; j < 9; ++j) coefficients[27*i+9*c+j] += weights[j] * radiance;
                        }
                    }
                }
            }
            const first = grid.getProbePosition(0, 0, 0, vector());
            const spacing = vector().set(grid.width/nx, grid.height/ny, grid.depth/nz);
            return { nx, ny, nz, first, spacing, coefficients };
        }
        /*
         * Resolve each receiver against its own volume. Never filter
         * across unrelated probe arrays on opposite sides of a wall.
         */
        const volumes = grids.sort((a,b) => b.priority-a.priority || b.id-a.id).map(Bake);
        const sum = new Float32Array(27);
        /*
         * Offset along the receiver normal by half a cell, then trilinearly
         * sample eight probes before evaluating the clamped diffuse term.
         */
        function Irradiance(p, n, albedo, roughness, data, index) {
            let volume;
            for (const candidate of volumes) {
                const { nx, ny, nz, first, spacing } = candidate;
                delta.subVectors(p, first).divide(spacing).addScaledVector(n, 0.5);
                if (delta.x < -0.51 || delta.y < -0.51 || delta.z < -0.51 ||
                    delta.x > nx-0.49 || delta.y > ny-0.49 || delta.z > nz-0.49) continue;
                volume = candidate;
                break;
            }
            if (!volume) return;
            const { nx, ny, nz, coefficients } = volume;
            const ix = Math.floor(delta.x), iy = Math.floor(delta.y), iz = Math.floor(delta.z);
            const fx = delta.x-ix, fy = delta.y-iy, fz = delta.z-iz;
            sum.fill(0);
            for (let i = 0; i < 8; ++i) {
                const x = Math.max(0, Math.min(nx-1, ix+(i&1)));
                const y = Math.max(0, Math.min(ny-1, iy+((i>>1)&1)));
                const z = Math.max(0, Math.min(nz-1, iz+(i>>2)));
                const w = (i&1 ? fx : 1-fx)*(i&2 ? fy : 1-fy)*(i&4 ? fz : 1-fz);
                const offset = 27*(x+nx*(y+ny*z));
                for (let j = 0; j < 27; ++j) sum[j] += w * coefficients[offset+j];
            }
            const { x,y,z } = n;
            /*
             * Use the analytic split-sum approximation for the frozen
             * view. Reserve single and multiple scattering energy for
             * the specular lobe so diffuse receivers do not glow.
             */
            const nv = Math.max(0, direction.subVectors(cameraPosition, p).normalize().dot(n));
            const r = 1 - roughness;
            const a = Math.min(r*r, 2**(-9.28*nv))*r + 0.0425 - 0.0275*roughness;
            const scale = 1.04 - 0.572*roughness - 1.04*a;
            const bias = 1.04*a + 0.022*roughness - 0.04;
            const diffuse = 1 - (0.04*scale + bias)/(1-(1-scale-bias)*(0.04+0.96/21));
            for (let c = 0; c < 3; ++c) {
                const k = c*9;
                const flux = sum[k] + x*sum[k+1] + y*sum[k+2] + z*sum[k+3] +
                    x*x*sum[k+4] + y*y*sum[k+5] + x*y*sum[k+6] + y*z*sum[k+7] + x*z*sum[k+8];
                data[index+c] = Math.max(0, flux) * albedo[c] * diffuse;
            }
            data[index+3] = 1;
        }

        const draws = new Map();
        const cameraPosition = camera.getWorldPosition(vector());
        for (const [node, chart] of charts) {
            const { width, height, layout, albedo } = chart;
            const values = new Float16Array(width*height*4);
            /*
             * Rasterize in UV space only. Every point stores the frozen
             * indirect term for the submitted material and view.
             */
            for (const { a,b,c } of chart.triangles) {
                const det = (b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x);
                if (Math.abs(det) < 1e-8) continue;
                const left = Math.max(0, Math.floor(Math.min(a.x,b.x,c.x)));
                const right = Math.min(width-1, Math.ceil(Math.max(a.x,b.x,c.x)));
                const top = Math.max(0, Math.floor(Math.min(a.y,b.y,c.y)));
                const bottom = Math.min(height-1, Math.ceil(Math.max(a.y,b.y,c.y)));
                for (let y = top; y <= bottom; ++y) {
                    for (let x = left; x <= right; ++x) {
                        const s = ((x-a.x)*(c.y-a.y)-(y-a.y)*(c.x-a.x))/det;
                        const t = ((y-a.y)*(b.x-a.x)-(x-a.x)*(b.y-a.y))/det;
                        if (s < -1e-6 || t < -1e-6 || s+t > 1.000001) continue;
                        point.copy(a.p).multiplyScalar(1-s-t).addScaledVector(b.p,s).addScaledVector(c.p,t);
                        normal.copy(a.n).multiplyScalar(1-s-t).addScaledVector(b.n,s).addScaledVector(c.n,t).normalize();
                        Irradiance(point, normal, albedo, node.material.roughness, values, 4*(x+y*width));
                    }
                }
            }
            const material = Object.create(node.material);
            material.emissive = { r: 1, g: 1, b: 1 };
            material.emissiveIntensity = 1;
            material.emissiveMap = { uuid: node.uuid + "-indirect", format: 1023, type: 1016,
                wrapS: 1001, wrapT: 1001, magFilter: 1006, minFilter: 1006,
                image: { width, height, data: new Uint16Array(values.buffer) } };
            const geometry = Object.create(node.geometry);
            geometry.uuid = node.uuid + "-chart";
            geometry.attributes = { ...node.geometry.attributes, uv: attribute(layout, 2) };
            draws.set(node, Object.assign(Object.create(node), { material, geometry }));
        }
        reasons.add("static single-bounce diffuse probe grid");
        return { grids: new Set(grids), draws };
    };
}
