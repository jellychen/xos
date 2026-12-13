/**
 * @file three-scene-overlays.mjs
 * @brief Convert stock screen-space inputs into portable native geometry for diagnostics.
 */

/**
 * @brief Freeze source texture coordinates or analyzer bins before the next tick.
 * @param {string} id Manifest entry for the observed presentation.
 * @details Runs inside the original page. The screenshot is reference-only. The
 * independently replayed mesh receives source images or vertex colors exclusively.
 */
export async function CaptureOverlay(id) {
    const THREE = await import("/build/three.module.js");
    const entries = [...window.__nerionFrames].filter(([, frame]) => frame.direct);
    if (!entries.length) return;
    const [root, { renderer, camera }] = entries[0];
    const canvas = renderer.domElement;
    const scene = new THREE.Scene();
    const lens = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.01, 10);
    lens.position.z = 1;
    lens.updateMatrixWorld();
    const reasons = [];
    if (id === "webgl_test_wide_gamut") {
        /*
         * Replay the two real scissor rectangles using clipped quads. Keep UVs
         * in full viewport coordinates before applying the author's fit matrix.
         */
        if (entries.length !== 2 || entries.some(([s, f]) =>
            !f.scissor || !s.background?.image?.width || f.renderer !== renderer)) return;
        const prior = renderer.getScissor(new THREE.Vector4());
        const extent = renderer.getSize(new THREE.Vector2());
        try {
            for (const [source, frame] of entries) {
                const { x, y, z, w } = frame.scissor;
                renderer.setScissor(x, y, z, w);
                renderer.render(source, frame.camera);
                if (!z || !w) continue;
                const map = source.background;
                const quad = new THREE.PlaneGeometry(2 * z / extent.x, 2 * w / extent.y);
                const uv = quad.attributes.uv;
                const point = new THREE.Vector2();
                map.updateMatrix();
                for (let i = 0; i < uv.count; ++i) {
                    point.set((x + z * uv.getX(i)) / extent.x, (y + w * uv.getY(i)) / extent.y);
                    point.applyMatrix3(map.matrix);
                    uv.setXY(i, point.x, point.y);
                }
                const texture = map.clone();
                texture.colorSpace = THREE.SRGBColorSpace;
                const mesh = new THREE.Mesh(quad, new THREE.MeshBasicMaterial({ map: texture }));
                mesh.position.set((2 * x + z) / extent.x - 1, (2 * y + w) / extent.y - 1, 0);
                scene.add(mesh);
            }
        } finally {
            renderer.setScissor(prior);
        }
        reasons.push("scissored source images converted to sRGB, no native P3 validation");
    } else {
        /*
         * The two audio pages draw a frequency strip and a blue intensity
         * ramp respectively. Capture only their numeric analyzer inputs.
         */
        const strip = id === "webaudio_visualizer";
        let bins;
        if (strip) {
            bins = root.children[0]?.material?.uniforms?.tAudioData?.value?.image?.data;
        } else {
            root.backgroundNode?.traverse?.(node => {
                if (node.isTextureNode && node.value?.image?.height === 1) bins = node.value.image.data;
            });
        }
        if (!(bins instanceof Uint8Array) || !bins.length || bins.length > 8192) return;
        renderer.render(root, camera);
        const positions = [], colors = [], indices = [];
        for (let i = 0; i < bins.length; ++i) {
            const level = bins[i] / 255;
            const left = 2 * i / bins.length - 1;
            const right = 2 * (i + 1) / bins.length - 1;
            const top = strip ? 2 * level - 1 : 1;
            const bottom = strip ? top - 0.025 : -1;
            positions.push(left, bottom, 0, right, bottom, 0, right, top, 0, left, top, 0);
            const start = 4 * i;
            indices.push(start, start + 1, start + 2, start, start + 2, start + 3);
            if (strip) {
                for (let j = 0; j < 4; ++j) colors.push(1, 1, 0);
            } else {
                colors.push(0, 0, level, 0, 0, level, 0, 0, 0, 0, 0, 0);
            }
        }
        const geometry = new THREE.BufferGeometry();
        geometry.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
        geometry.setAttribute("color", new THREE.Float32BufferAttribute(colors, 3));
        geometry.setIndex(indices);
        const graph = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ vertexColors: true }));
        if (strip) {
            /*
             * The analyzer emits unprojected clip coordinates. Its unit plane
             * covers only the middle half of the viewport on each axis.
             */
            const plane = root.children[0].geometry;
            graph.scale.set(plane.parameters.width / 2, plane.parameters.height / 2, 1);
            const base = new THREE.Mesh(plane, new THREE.MeshBasicMaterial({ color: 0x202020 }));
            base.position.z = -0.01;
            scene.add(base);
        }
        scene.add(graph);
        scene.background = new THREE.Color(0);
        reasons.push("frozen analyzer bins, visualization only");
    }
    scene.updateMatrixWorld();
    window.__nerionOverlay = { scene, renderer, camera: lens, reasons,
        png: canvas.toDataURL("image/png").split(",")[1] };
}

/**
 * @brief Preserve CSS3D transforms as textured native quads.
 * @details Use the original element image or draw glyphs from its DOM text
 * and computed style. No browser viewport pixels enter the native scene.
 */
export async function CaptureCssLayers() {
    const THREE = await import("/build/three.module.js");
    const submission = [...window.__nerionFrames].find(([, frame]) => frame.css);
    if (!submission) return;
    const [root, { renderer, camera }] = submission;
    const layers = [];
    root.traverseVisible(node => {
        if (node.isCSS3DObject && node.element.offsetWidth && node.element.offsetHeight &&
            node.layers.test(camera.layers)) layers.push(node);
    });
    if (!layers.length) return;
    window.__nerionFreezeCss = true;
    const scene = new THREE.Scene();
    const lens = camera.clone();
    const cache = new Map();
    const background = getComputedStyle(document.body).backgroundColor;
    scene.background = new THREE.Color(background);
    const reasons = ["CSS3D quad replay, DOM filters and text effects approximated"];
    const pending = [];
    for (const node of layers) {
        const element = node.element;
        const width = element.offsetWidth, height = element.offsetHeight;
        const key = element.currentSrc || element;
        if (!cache.has(key)) {
            const material = new THREE.MeshBasicMaterial({
                transparent: true, depthWrite: false, side: THREE.DoubleSide,
            });
            const style = getComputedStyle(element);
            if (element instanceof HTMLImageElement) {
                material.map = new THREE.Texture(element);
                material.map.colorSpace = THREE.SRGBColorSpace;
            } else if (!element.children.length) {
                material.color.setStyle(style.backgroundColor);
            } else {
                const tile = new OffscreenCanvas(width, height);
                const context = tile.getContext("2d");
                context.fillStyle = style.backgroundColor;
                context.fillRect(0, 0, width, height);
                context.strokeStyle = style.borderColor;
                context.strokeRect(0.5, 0.5, width - 1, height - 1);
                for (const child of element.children) {
                    const text = getComputedStyle(child);
                    context.fillStyle = text.color;
                    context.font = text.fontWeight + " " + text.fontSize + " " + text.fontFamily;
                    context.textAlign = "center";
                    context.textBaseline = "middle";
                    const lines = child.innerText.split("\n");
                    const dy = child.offsetHeight / lines.length;
                    for (let line = 0; line < lines.length; ++line) {
                        context.fillText(lines[line], child.offsetLeft + child.offsetWidth / 2,
                            child.offsetTop + (line + 0.5) * dy);
                    }
                }
                pending.push(createImageBitmap(tile).then(bitmap => {
                    material.map = new THREE.Texture(bitmap);
                    material.map.colorSpace = THREE.SRGBColorSpace;
                }));
            }
            cache.set(key, material);
        }
        const mesh = new THREE.Mesh(new THREE.PlaneGeometry(width, height), cache.get(key));
        node.matrixWorld.decompose(mesh.position, mesh.quaternion, mesh.scale);
        if (node.isCSS3DSprite) {
            lens.getWorldQuaternion(mesh.quaternion);
            mesh.rotateZ(node.rotation2D);
        }
        scene.add(mesh);
    }
    await Promise.all(pending);
    scene.updateMatrixWorld();
    /*
     * Keep only the 3D surface visible for the isolated reference. The
     * independent uninstrumented page preview retains its original controls.
     */
    let child = renderer.domElement;
    while (child?.parentElement && child !== document.body) {
        for (const other of child.parentElement.children) {
            if (other !== child) other.style.visibility = "hidden";
        }
        child = child.parentElement;
    }
    window.__nerionOverlay = { scene, renderer, camera: lens, reasons, css: true };
}
