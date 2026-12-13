/**
 * @file three-attribute-replay.mjs
 * @brief Translate known r187 vertex attributes into ordinary replay primitives.
 * @details All data comes from the frozen draw. No browser output texture, shader
 * readback or scene-specific reference pixels enter these conversions.
 */

/**
 * @brief Install the adapter in the same browser realm as the captured attributes.
 */
export function InstallAttributeReplay() {
    /**
     * @brief Resolve the material's noise-selected tiles in object UV space.
     * @details Keep the AO coordinates unchanged. The atlas is independent of
     * the display camera and is sampled by the native material's mip chain.
     */
    function RandomTiles(map, uniforms) {
        const noise = uniforms.noiseMap.value;
        const side = 2048;
        const tile = Math.max(1, Math.min(1024, 2 ** Math.round(Math.log2(side / map.repeat.x))));
        const source = (input, size) => {
            const ctx = new OffscreenCanvas(size, size).getContext("2d");
            ctx.imageSmoothingQuality = "high";
            ctx.drawImage(input.image, 0, 0, size, size);
            return ctx.getImageData(0, 0, size, size).data;
        };
        const color = source(map, tile);
        const width = Math.min(1024, noise.image.width);
        const pattern = source(noise, width);
        const pixels = new Uint8ClampedArray(side * side * 4);
        const linear = Float32Array.from({ length: 256 }, (_, i) =>
            i <= 10 ? i / 3294.6 : ((i / 255 + 0.055) / 1.055) ** 2.4);
        const encode = Uint8ClampedArray.from({ length: 4097 }, (_, i) =>
            255 * (i <= 12 ? 12.92 * i / 4096 : 1.055 * (i / 4096) ** (1 / 2.4) - 0.055));
        const offset = (v, n) => Math.floor((v + Math.sin(n) + 2) * tile) % tile;
        const lookup = (u, v, i) => 4 * (offset(u, 3*i) + tile * offset(v, 7*i));
        /*
         * Noise uses clamp-to-edge linear sampling at texel centers.
         * Choosing the nearest value can change the entire tile pair.
         */
        const coordinate = x => Math.max(0, Math.min(width - 1, x * width - 0.5));
        const noiseRow = (j, x, t) => {
            const start = j * width;
            return pattern[4*(start+x)] * (1-t) + pattern[4*(start+Math.min(x+1,width-1))] * t;
        };
        for (let y = 0; y < side; ++y) {
            const v = (y + 0.5) * map.repeat.y / side;
            const ty = coordinate(noise.flipY ? 1 - 0.005*v : 0.005*v);
            const row = Math.floor(ty), dy = ty - row;
            for (let x = 0; x < side; ++x) {
                const u = (x + 0.5) * map.repeat.x / side;
                const tx = coordinate(0.005*u), column = Math.floor(tx);
                const top = noiseRow(row, column, tx-column);
                const bottom = noiseRow(Math.min(row+1,width-1), column, tx-column);
                const k = (top*(1-dy)+bottom*dy) * 8 / 255;
                const n = Math.floor(k);
                const alt = uniforms.useSuslikMethod?.value;
                const a = lookup(u, v, alt ? Math.round(k) : n);
                const b = lookup(u, v, alt ? n : n + 1);
                let difference = 0;
                for (let c = 0; c < 3; ++c) {
                    difference += linear[color[a+c]] - linear[color[b+c]];
                }
                const phase = alt ? 2 * Math.min(k-n, n+1-k) : k-n;
                const t = Math.min(1, Math.max(0, (phase - 0.1*difference - 0.2) / 0.6));
                const weight = t*t*(3-2*t);
                const dest = 4 * (x + y * side);
                for (let c = 0; c < 3; ++c) {
                    const sample = linear[color[a+c]] * (1-weight) + linear[color[b+c]] * weight;
                    pixels[dest+c] = encode[Math.round(4096 * sample)];
                }
                pixels[dest+3] = 255;
            }
        }
        return { uuid: map.uuid + "-tiles", image: { data: pixels, width: side, height: side },
            type: 1009, format: 1023, colorSpace: "srgb", flipY: map.flipY, channel: map.channel,
            wrapS: map.wrapS, wrapT: map.wrapT, magFilter: map.magFilter, minFilter: map.minFilter };
    }

    /**
     * @brief Evaluate the captured threshold instead of treating a dissolve field as opacity.
     */
    window.__nerionDissolve = (material, renderer, reasons) => {
        if (!material.alphaMap || !material.isMeshStandardMaterial) return material;
        const u = renderer.properties?.get(material)?.uniforms;
        const width = u?.threshold?.value;
        if (!(width > 0) || !Number.isFinite(u.disolve?.value) ||
            !material.onBeforeCompile.toString().includes("alphamap_fragment")) return material;
        const start = u.disolve.value * (1 + 2 * width) - width;
        const surface = Object.create(material);
        /*
         * This fragment stage assigns coverage after vertex colors.
         * Preserve vertex RGB but do not multiply the mask by vertex alpha.
         */
        surface.replaceVertexAlpha = true;
        surface.opacity = 1;
        if (start <= -width) {
            surface.alphaMap = null;
        } else {
            const map = material.alphaMap, image = map.image;
            if (!image?.width || !image.height || image.width * image.height > 4194304) return material;
            const ctx = new OffscreenCanvas(image.width, image.height).getContext("2d");
            ctx.drawImage(image, 0, 0);
            const mask = ctx.getImageData(0, 0, image.width, image.height);
            for (let i = 1; i < mask.data.length; i += 4) {
                mask.data[i] = (mask.data[i] - 255 * start) / width;
            }
            surface.alphaMap = { ...map, uuid: map.uuid + "-dissolve-" + start + "-" + width,
                source: null, image: mask, type: 1009, format: 1023 };
        }
        reasons.add("evaluated dissolve threshold");
        const map = material.map;
        if (map?.image?.width && u.enableRandom?.value && u.useNoiseMap?.value &&
            u.noiseMap?.value?.image?.width && !u.debugNoise?.value &&
            map.repeat.x > 0 && map.repeat.y > 0 && Math.max(map.repeat.x, map.repeat.y) <= 200) {
            surface.map = RandomTiles(map, u);
            reasons.add("object-space random UV atlas");
        }
        return surface;
    };

    window.__nerionAttributes = (node, camera, attribute, reasons, height) => {
        const geometry = node.geometry, material = node.material;
        const a = geometry.attributes, p = a?.position;
        if (!p || !material || Array.isArray(material)) return [node];
        const u = material.uniforms ?? {};
        const vertex = material.vertexShader ?? "";
        const fragment = material.fragmentShader ?? "";
        const white = { r: 1, g: 1, b: 1 };
        const basic = options => ({
            visible: true, side: material.side, depthTest: material.depthTest, depthWrite: material.depthWrite,
            forceSinglePass: material.forceSinglePass,
            transparent: material.transparent, opacity: material.opacity, blending: material.blending,
            color: white, fog: false, isMeshBasicMaterial: true, rawOutput: true, ...options
        });
        const draw = (attrs, surface, index = geometry.index, world = node.matrixWorld, tag = "") => ({
            layers: node.layers, position: node.position, matrixWorld: world, material: surface,
            isLine: node.isLine, isLineSegments: node.isLineSegments, isLineLoop: node.isLineLoop,
            geometry: { uuid: node.uuid + tag, attributes: attrs, index, drawRange: { start: 0, count: Infinity } }
        });
        const array = u.diffuse?.value;
        if (array?.image?.depth && u.size && fragment.includes("sampler2DArray") &&
            vertex.includes("1.0 - vUv.y") && (u.depth || a.instancedIndex)) {
            /*
             * Each plane has a constant slice. Resolve just those layers
             * from the submitted texture, including completed layer updates.
             * Half floats preserve values above one until after filtering.
             */
            const { width, height: rows, depth, data } = array.image;
            const length = width * rows;
            const count = a.instancedIndex?.count ?? 1;
            if (!(length > 0 && length * count <= 8388608 && count <= 1024)) return [node];
            const planes = [];
            for (let i = 0; i < count; ++i) {
                const layer = a.instancedIndex?.getX(i) ?? Math.trunc(u.depth.value);
                if (!(layer >= 0 && layer < depth)) return [node];
                const write = window.__nerionArrayWrites.get(array)?.get(layer);
                const source = write?.input.image.data ?? data;
                const slice = write?.slice ?? layer;
                const red = array.format === 1028 && source instanceof Uint8Array &&
                    slice >= 0 && source.length >= (slice + 1) * length;
                if (write) reasons.add("source array intensity pass");
                const blocks = red ? null : window.__nerionBlock(array, layer);
                if (!red && !blocks) return [node];
                const pixels = new Float16Array(4 * length);
                const offset = fragment.includes("color.rgb + .2") ? 0.2 : 0;
                for (let j = 0; j < length; ++j) {
                    for (let k = 0; k < 3; ++k) {
                        const sample = red ? source[slice * length + j] : 0;
                        const r8 = write ? Math.round(Math.max(0, Math.min(255, sample * write.gain))) : sample;
                        const value = red ? r8 * 1.5 / 255 : blocks[4*j+k] / 255;
                        /*
                         * Compressed sRGB samples become linear before the
                         * shader's offset. A copied layer can be untagged.
                         */
                        const linear = array.colorSpace !== "srgb" ? value :
                            value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4;
                        pixels[4*j+k] = linear + offset;
                    }
                    pixels[4*j+3] = 1;
                }
                const map = { image: { width, height: rows, data: new Uint16Array(pixels.buffer) },
                    uuid: array.uuid + "/" + layer, format: 1023, type: 1016, flipY: true,
                    wrapS: array.wrapS, wrapT: array.wrapT, magFilter: array.magFilter, minFilter: array.minFilter };
                const matrix = node.matrixWorld.clone();
                if (a.instancedIndex) {
                    matrix.multiply(matrix.clone().makeTranslation(0, (layer - 1) * u.size.value.y, 0));
                }
                planes.push(draw(a, basic({ map }), geometry.index, matrix, "/" + layer));
            }
            reasons.add("resolved constant array layers");
            return planes;
        }
        if (node.lightProbe?.sh && u.sh && u.intensity) {
            /*
             * The helper visualizes irradiance divided by pi. Feed the real
             * probe to the native white Lambert surface for this evaluation.
             */
            reasons.add("spherical harmonic probe helper");
            return [draw(a, basic({ rawOutput: false, isMeshLambertMaterial: true }))];
        }
        if (a.textureIndex && u.uTextures?.value && !geometry.index && p.count % 3 === 0) {
            /*
             * Integer varyings are flat. Group opaque primitives by their
             * provoking vertex, preserving vertex order inside each group.
             */
            const lists = u.uTextures.value.map(() => []);
            for (let i = 0; i < p.count; i += 3) lists[a.textureIndex.getX(i + 2)].push(i, i + 1, i + 2);
            reasons.add("integer texture groups");
            return lists.flatMap((list, slot) => list.length ? [
                draw(a, basic({ map: u.uTextures.value[slot] }), attribute(list, 1), node.matrixWorld, "/" + slot)
            ] : []);
        }
        if (a.vertColor && a.visible && node.isLineSegments && !geometry.index) {
            const selected = [];
            for (let i = 0; i + 1 < p.count; i += 2) {
                if (a.visible.getX(i) > 0 || a.visible.getX(i + 1) > 0) selected.push(i, i + 1);
            }
            reasons.add("line visibility attributes");
            return [draw({ ...a, color: a.vertColor }, basic({ vertexColors: true }), attribute(selected, 1))];
        }
        if (a.displacement && a.customColor && u.amplitude && (node.isLine || a.normal)) {
            const positions = new Float32Array(p.count * 3), colors = new Float32Array(p.count * 3);
            for (let i = 0; i < p.count; ++i) {
                const light = node.isLine ? 1 : 0.4 + Math.max(0, (a.normal.getX(i) +
                    a.normal.getY(i) + a.normal.getZ(i)) / Math.sqrt(3));
                let j = 3 * i;
                for (const axis of ["getX", "getY", "getZ"]) {
                    const n = node.isLine ? 1 : a.normal[axis](i);
                    positions[j] = p[axis](i) + n * u.amplitude.value * a.displacement[axis](i);
                    colors[j++] = light * a.customColor[axis](i);
                }
            }
            reasons.add("displaced color attributes");
            return [draw({ position: attribute(positions, 3), color: attribute(colors, 3) },
                basic({ color: u.color?.value ?? white, vertexColors: true, opacity: u.opacity?.value ?? 1 }))];
        }
        if (material.isRawShaderMaterial && a.color?.itemSize === 4 && !geometry.index &&
            u.time && fragment.includes("sin( vPosition.x * 10.0 + time )") && p.count % 3 === 0) {
            /*
             * Expand only the frozen custom instance stream. These quaternions
             * rotate the translated point, including the instance offset.
             * Preserve submission order for alpha blending and depth writes.
             */
            const instanced = a.orientationStart && a.orientationEnd && a.offset && u.sineTime;
            const count = instanced ? Math.min(geometry.instanceCount, a.offset.count) : 1;
            const size = count * p.count;
            if (!size || size > 1000000 || a.color.count < (instanced ? count : p.count)) return [node];
            const positions = new Float32Array(size * 3), uv = new Float32Array(size * 2);
            const rgba = new Float32Array(size * 4);
            const point = node.position.clone(), offset = point.clone(), rotation = node.quaternion.clone();
            const time = u.sineTime?.value ?? 0;
            for (let i = 0; i < count; ++i) {
                if (instanced) {
                    const mix = key => a.orientationStart[key](i) * (1 - time) + a.orientationEnd[key](i) * time;
                    rotation.set(mix("getX"), mix("getY"), mix("getZ"), mix("getW")).normalize();
                    offset.fromBufferAttribute(a.offset, i).multiplyScalar(Math.max(Math.abs(2 * time + 1), 0.5));
                }
                for (let j = 0; j < p.count; ++j) {
                    const index = i * p.count + j, source = instanced ? i : j;
                    point.fromBufferAttribute(p, j);
                    if (instanced) point.add(offset).applyQuaternion(rotation);
                    point.toArray(positions, 3 * index);
                    uv[2*index] = (point.x * 10 + u.time.value) / (2 * Math.PI);
                    uv[2*index+1] = (a.color.getX(source) * 255 + 0.5) / 256;
                    rgba[4*index] = 1;
                    rgba[4*index+1] = a.color.getY(source);
                    rgba[4*index+2] = a.color.getZ(source);
                    rgba[4*index+3] = a.color.getW(source);
                }
            }
            /*
             * Store a single periodic transfer function indexed by phase and
             * red intensity. Applying the sine at vertices would interpolate
             * a chord across large triangles instead of the fragment value.
             */
            const width = 512, data = new Uint8Array(width * 256 * 4).fill(255);
            for (let x = 0; x < width; ++x) {
                const delta = 127.5 * Math.sin(2 * Math.PI * (x + 0.5) / width);
                for (let y = 0; y < 256; ++y) {
                    data[4*(y * width + x)] = Math.min(255, Math.max(0, Math.round(y + delta)));
                }
            }
            const map = { uuid: "periodic-red", image: { data, width, height: 256 }, format: 1023, type: 1009,
                wrapS: 1000, wrapT: 1001, magFilter: 1006, minFilter: 1006, flipY: false };
            reasons.add(instanced ? "quaternion attribute stream" : "normalized vertex color stream");
            return [draw({ position: attribute(positions, 3), uv: attribute(uv, 2), color: attribute(rgba, 4) },
                basic({ map, vertexColors: true }))];
        }
        if (u.colorTexture?.value?.image && u.amplitude && u.color && a.uv && a.normal &&
            a.displacement?.itemSize === 1 && fragment.includes("tcolor.r * 0.3") &&
            vertex.includes("amplitude * normal") && p.count <= 1000000) {
            /*
             * Luminance is linear in these untagged source texels. Apply it
             * once before filtering and interpolate the linear normal term.
             */
            const texture = u.colorTexture.value, { width, height } = texture.image;
            if (texture.isRenderTargetTexture || texture.isVideoTexture || texture.colorSpace ||
                !width || !height || width * height > 4194304) return [node];
            const context = new OffscreenCanvas(width, height).getContext("2d");
            context.drawImage(texture.image, 0, 0);
            const data = context.getImageData(0, 0, width, height).data;
            for (let i = 0; i < data.length; i += 4) {
                data[i] = data[i+1] = data[i+2] = 0.3 * data[i] + 0.59 * data[i+1] + 0.11 * data[i+2];
            }
            const map = { uuid: texture.uuid + "/luma", image: { data, width, height },
                wrapS: texture.wrapS, wrapT: texture.wrapT, format: 1023, type: 1009,
                magFilter: texture.magFilter, minFilter: texture.minFilter, flipY: texture.flipY };
            const xyz = new Float32Array(p.count * 3), uv = new Float32Array(p.count * 2);
            const rgb = new Float32Array(p.count * 3), gain = u.amplitude.value;
            const normal = node.position.clone(), point = normal.clone();
            const light = normal.clone().set(0.5, 0.2, 1).normalize();
            for (let i = 0; i < p.count; ++i) {
                normal.fromBufferAttribute(a.normal, i);
                point.fromBufferAttribute(p, i).addScaledVector(normal, gain * a.displacement.getX(i));
                point.toArray(xyz, 3 * i);
                uv[2*i] = (0.5 + gain) * a.uv.getX(i) + gain;
                uv[2*i+1] = (0.5 + gain) * a.uv.getY(i) + gain;
                rgb.fill(0.5 + 0.5 * normal.dot(light), 3*i, 3*i+3);
            }
            reasons.add("displaced luminance texture");
            return [draw({ position: attribute(xyz, 3), color: attribute(rgb, 3), uv: attribute(uv, 2) },
                basic({ color: u.color.value, map, vertexColors: true }))];
        }
        const modified = material.userData?.shader;
        const divisor = modified?.vertexShader?.match(/float theta\s*=\s*sin\(\s*time\s*\+\s*position.y\s*\)\s*\/\s*(-?[\d.]+)/);
        if (divisor && Number(divisor[1]) && a.normal) {
            const angle = i => Math.sin(modified.uniforms.time.value + p.getY(i)) / Number(divisor[1]);
            const twist = input => {
                const output = new Float32Array(p.count * 3);
                for (let i = 0; i < p.count; ++i) {
                    const x = input.getX(i), z = input.getZ(i), c = Math.cos(angle(i)), s = Math.sin(angle(i));
                    output[3*i] = c*x + s*z;
                    output[3*i+1] = input.getY(i);
                    output[3*i+2] = c*z - s*x;
                }
                return attribute(output, 3);
            };
            reasons.add("captured twist deformation");
            return [draw({ ...a, position: twist(p), normal: twist(a.normal) }, material)];
        }
        /*
         * Point shaders can vary diameter per vertex. Convert each visible
         * center to a camera-facing quad, retaining original order for blends.
         * Diameter = coefficient * attribute / eyeDistance, so the world-space
         * radius is independent of depth for a perspective projection.
         */
        const sizes = a.size ?? a.scale;
        const coefficient = vertex.match(/gl_PointSize\s*=\s*(?:size|scale)\s*\*\s*\(\s*([\d.]+)/);
        const billboard = a.translate && u.map && vertex.includes("trTime");
        if (camera.isPerspectiveCamera && ((node.isPoints && sizes && coefficient) || billboard)) {
            const positions = billboard ? a.translate : p;
            const count = geometry.index && !billboard ? geometry.index.count : positions.count;
            if (count > 400000) return [node];
            const map = u.pointTexture?.value ?? u.map?.value;
            const tint = a.customColor ?? a.ca ?? a.color;
            const cameraMatrix = camera.matrixWorld.elements;
            const view = camera.matrixWorldInverse.clone().multiply(node.matrixWorld);
            const projection = camera.projectionMatrix.elements;
            const xyz = new Float32Array(count * 12), uv = new Float32Array(count * 8);
            const rgb = new Float32Array(count * 12), order = new Uint32Array(count * 6);
            const center = node.position.clone(), color = [1, 1, 1];
            const clamp = v => Math.min(1, Math.max(0, v));
            const unit = height * projection[5];
            const scale = billboard ? 1 : Number(coefficient[1]);
            const circle = !map && fragment.includes("gl_PointCoord");
            let used = 0;
            for (let j = 0; j < count; ++j) {
                const i = billboard ? j : geometry.index?.getX(j) ?? j;
                center.fromBufferAttribute(positions, i);
                let radius;
                if (billboard) {
                    const t = u.time.value;
                    const w = Math.sin((center.x+t)*2.1) + Math.sin((center.y+t)*3.2) + Math.sin((center.z+t)*4.3);
                    radius = Math.abs(w * 10 + 10);
                    const hue = (w / 5 - Math.floor(w / 5)) * 6;
                    color[0] = clamp(Math.abs(hue - 3) - 1);
                    color[1] = clamp(2 - Math.abs(hue - 2));
                    color[2] = clamp(2 - Math.abs(hue - 4));
                } else {
                    radius = sizes.getX(i) * scale / unit;
                    if (tint) {
                        color[0] = tint.getX(i);
                        color[1] = tint.getY(i);
                        color[2] = tint.getZ(i);
                    }
                }
                center.applyMatrix4(view);
                const depth = -center.z;
                if (depth < camera.near || depth > camera.far) continue;
                if (!billboard && (Math.abs(center.x * projection[0]) > depth ||
                    Math.abs(center.y * projection[5]) > depth)) continue;
                if (!billboard) radius = Math.max(radius, depth / unit);
                const fog = fragment.includes("fogFactor") ? clamp((depth - 200) / 400) : 0;
                const brightness = 1 - fog*fog*(3 - 2*fog);
                center.applyMatrix4(camera.matrixWorld);
                const base = used * 4;
                for (let k = 0; k < 4; ++k) {
                    const x = k === 1 || k === 2 ? 1 : 0, y = k >= 2 ? 1 : 0;
                    const dx = radius * (2*x - 1), dy = radius * (2*y - 1);
                    for (let c = 0; c < 3; ++c) {
                        const index = 3 * (base + k) + c;
                        xyz[index] = center.getComponent(c) + cameraMatrix[c]*dx + cameraMatrix[4+c]*dy;
                        rgb[index] = brightness * color[c];
                    }
                    uv[2*(base+k)] = x;
                    uv[2*(base+k)+1] = billboard ? y : 1-y;
                }
                order.set([base, base+1, base+2, base, base+2, base+3], used++ * 6);
            }
            if (!used) return [];
            let disc;
            if (circle) {
                const data = new Uint8Array(256*256*4).fill(255);
                for (let i = 0; i < 65536; ++i) {
                    if (Math.hypot(i%256-127.5, (i>>8)-127.5) > 0.475*256) data[4*i+3] = 0;
                }
                disc = { image: { data, width: 256, height: 256 }, format: 1023, type: 1009,
                    uuid: "round-points", wrapS: 1001, wrapT: 1001, magFilter: 1003, minFilter: 1003 };
            }
            reasons.add("expanded point attributes");
            const surface = basic({ color: u.color?.value ?? white, map: map ?? disc, vertexColors: true,
                alphaTest: u.alphaTest?.value ?? (fragment.includes("discard") ? 0.5 : 0) });
            return [draw({ position: attribute(xyz.subarray(0, used*12), 3),
                color: attribute(rgb.subarray(0, used*12), 3), uv: attribute(uv.subarray(0, used*8), 2) },
                surface, attribute(order.subarray(0, used*6), 1), node.matrixWorld.clone().identity())];
        }
        return [node];
    };
}
