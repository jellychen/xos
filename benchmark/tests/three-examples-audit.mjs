/**
 * @file three-examples-audit.mjs
 * @brief Exercise every example in a stock Three.js examples manifest in an isolated browser.
 */

import { createReadStream } from "node:fs";
import { createHash } from "node:crypto";
import { appendFile, mkdir, readFile, realpath, stat, writeFile } from "node:fs/promises";
import { createServer } from "node:http";
import { once } from "node:events";
import { extname, isAbsolute, relative, resolve, sep } from "node:path";
import { createRequire } from "node:module";
import { parseArgs } from "node:util";
import { KnownExclusion, ObservedExclusion } from "./three-example-scope.mjs";
import { ObserveScenes, SaveScene } from "./three-scene-capture.mjs";

const args = parseArgs({
    options: {
        site: { type: "string" },
        manifest: { type: "string" },
        "example-base": { type: "string" },
        output: { type: "string" },
        "scene-output": { type: "string" },
        select: { type: "string", multiple: true },
        jobs: { type: "string", default: "4" },
        timeout: { type: "string", default: "7500" },
        resume: { type: "boolean" },
        strict: { type: "boolean" },
        "nerion-scope": { type: "boolean" },
        "retry-failed": { type: "boolean" },
    },
}).values;
const jobCount = Number(args.jobs);
const settleLimit = Number(args.timeout);
if (!args.output || (!args.site && (!args.manifest || !args["example-base"])) ||
    !Number.isInteger(jobCount) || jobCount < 1 || jobCount > 8 ||
    !Number.isInteger(settleLimit) || settleLimit < 1000 || settleLimit > 60000) {
    throw new Error("Use --site THREE_DIRECTORY --output DIRECTORY [--jobs 4] [--timeout 7500] " +
        "[--strict] [--nerion-scope] [--resume --retry-failed]. " +
        "For a hosted reference use --manifest FILE --example-base URL --output DIRECTORY.");
}

const mime = new Map(Object.entries({
    ".html": "text/html", ".js": "text/javascript", ".mjs": "text/javascript", ".css": "text/css",
    ".json": "application/json", ".wasm": "application/wasm", ".svg": "image/svg+xml",
    ".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".webp": "image/webp",
    ".avif": "image/avif", ".gif": "image/gif", ".mp4": "video/mp4", ".webm": "video/webm",
    ".ogg": "audio/ogg", ".mp3": "audio/mpeg", ".woff2": "font/woff2",
    ".glb": "model/gltf-binary", ".gltf": "model/gltf+json", ".ktx2": "image/ktx2",
}));

/**
 * @brief Serve the checked-out example tree, including seekable media resources.
 * @param {string} root Absolute real path of the upstream repository.
 * @return {Promise<import("node:http").Server>} Server bound only to loopback.
 */
async function StartExampleServer(root) {
    const inside = candidate => {
        const child = relative(root, candidate);
        return child !== ".." && !child.startsWith(".." + sep) && !isAbsolute(child);
    };
    const server = createServer(async (request, response) => {
        let path;
        try {
            path = decodeURIComponent(new URL(request.url, "http://127.0.0.1").pathname);
            let candidate = await realpath(resolve(root, "." + path));
            if (!inside(candidate)) {
                response.writeHead(403).end();
                return;
            }
            let file = await stat(candidate);
            if (file.isDirectory()) {
                candidate = await realpath(resolve(candidate, "index.html"));
                if (!inside(candidate)) {
                    response.writeHead(403).end();
                    return;
                }
                file = await stat(candidate);
            }
            if (!file.isFile()) {
                response.writeHead(404).end();
                return;
            }
            const headers = {
                "Content-Type": mime.get(extname(candidate).toLowerCase()) || "application/octet-stream",
                "Content-Length": file.size,
                "Accept-Ranges": "bytes",
                "Cross-Origin-Opener-Policy": "same-origin",
                "Cross-Origin-Embedder-Policy": "credentialless",
            };
            let range;
            if (request.headers.range) {
                const match = /^bytes=(\d+)-(\d*)$/.exec(request.headers.range);
                if (match) {
                    const start = Number(match[1]);
                    const end = Math.min(match[2] ? Number(match[2]) : file.size - 1, file.size - 1);
                    if (start > end) {
                        response.writeHead(416, { "Content-Range": `bytes */${file.size}` }).end();
                        return;
                    }
                    range = { start, end };
                    headers["Content-Length"] = end - start + 1;
                    headers["Content-Range"] = `bytes ${start}-${end}/${file.size}`;
                }
            }
            response.writeHead(range ? 206 : 200, headers);
            if (request.method === "HEAD") {
                response.end();
                return;
            }
            const stream = createReadStream(candidate, range);
            stream.on("error", () => response.destroy());
            response.on("close", () => stream.destroy());
            stream.pipe(response);
        } catch (error) {
            if (response.headersSent) response.destroy();
            // Chrome requests a favicon from a new origin even when the demo
            // declares none. Like a static host with no icon, return no content.
            else if (error.code === "ENOENT" && path === "/favicon.ico") response.writeHead(204).end();
            else response.writeHead(error.code === "ENOENT" ? 404 : 400).end();
        }
    });
    server.listen(0, "127.0.0.1");
    await once(server, "listening");
    return server;
}

/**
 * @brief Count submissions without reading GPU pixels or touching demo materials or assets.
 */
function InstallRenderEvidence() {
    const evidence = { webgl: 0, webgpu: 0, canvas2d: 0, workers: 0, lost: 0 };
    // Track contexts separately from draw counts. A loading 3D page may draw only
    // its Canvas2D stats until the model arrives, and must stay in the renderer scope.
    const canvasContexts = new WeakMap();
    const drawnCanvases = new WeakSet();
    Object.defineProperty(window, "__threeAudit", { value: evidence });
    Object.defineProperty(window, "__threeAuditCanvases", { value: { canvasContexts, drawnCanvases } });
    const contextDescriptor = Object.getOwnPropertyDescriptor(HTMLCanvasElement.prototype, "getContext");
    Object.defineProperty(HTMLCanvasElement.prototype, "getContext", {
        ...contextDescriptor,
        value: function (kind, ...parameters) {
            const context = Reflect.apply(contextDescriptor.value, this, [kind, ...parameters]);
            if (context && typeof kind === "string") canvasContexts.set(this, kind);
            return context;
        },
    });
    const monitor = (prototype, names, evidenceKey, afterDraw) => {
        if (!prototype) return;
        for (const name of names) {
            const descriptor = Object.getOwnPropertyDescriptor(prototype, name);
            if (typeof descriptor?.value !== "function") continue;
            const delegate = descriptor.value;
            Object.defineProperty(prototype, name, {
                ...descriptor,
                value: function (...parameters) {
                    const result = Reflect.apply(delegate, this, parameters);
                    ++evidence[evidenceKey];
                    afterDraw?.(this);
                    return result;
                },
            });
        }
    };
    /*
     * BatchedMesh can draw exclusively through the extension. Count its real
     * submissions once, even if several canvases share an extension prototype.
     */
    const tracked = new WeakSet();
    for (const context of [window.WebGLRenderingContext, window.WebGL2RenderingContext]) {
        monitor(context?.prototype, ["drawArrays", "drawElements", "drawRangeElements",
            "drawArraysInstanced", "drawElementsInstanced"], "webgl");
        if (!context) continue;
        const getExtension = context.prototype.getExtension;
        context.prototype.getExtension = function (...args) {
            const extension = Reflect.apply(getExtension, this, args);
            if (extension && String(args[0]).toLowerCase() === "webgl_multi_draw") {
                const prototype = Object.getPrototypeOf(extension);
                if (prototype && !tracked.has(prototype)) {
                    tracked.add(prototype);
                    monitor(prototype, ["multiDrawArraysWEBGL", "multiDrawElementsWEBGL",
                        "multiDrawArraysInstancedWEBGL", "multiDrawElementsInstancedWEBGL"], "webgl");
                }
            }
            return extension;
        };
    }
    monitor(window.GPUQueue?.prototype, ["submit"], "webgpu");
    monitor(window.CanvasRenderingContext2D?.prototype, ["drawImage", "fillRect", "fill", "stroke",
        "fillText", "strokeText", "putImageData"], "canvas2d", context => drawnCanvases.add(context.canvas));
    monitor(window.HTMLCanvasElement?.prototype, ["transferControlToOffscreen"], "workers");
    addEventListener("webglcontextlost", () => ++evidence.lost, true);
}

/**
 * @brief Collect rendering signals and detect capabilities that require a different host.
 * @return {object} Structured snapshot without third-party page markup.
 */
function ReadEvidence() {
    const visible = (element) => {
        const rectangle = element.getBoundingClientRect();
        return rectangle.width > 8 && rectangle.height > 8 &&
            getComputedStyle(element).visibility !== "hidden";
    };
    const body = document.body;
    const text = body?.innerText || "";
    const canvases = [...document.querySelectorAll("canvas")].filter(visible);
    const { canvasContexts, drawnCanvases } = window.__threeAuditCanvases;
    return {
        ...window.__threeAudit,
        canvases: canvases.length,
        gpuCanvases: canvases.filter(canvas => /^(?:experimental-)?webgl2?$|^webgpu$/
            .test(canvasContexts.get(canvas) || "")).length,
        paintedCanvases2d: canvases.filter(canvas => drawnCanvases.has(canvas)).length,
        visibleVideos: [...document.querySelectorAll("video")].filter(video =>
            visible(video) && video.readyState >= video.HAVE_CURRENT_DATA && video.videoWidth > 0).length,
        vector: document.querySelectorAll("svg path, svg polygon, svg circle").length,
        transformed: [...document.querySelectorAll("div, img")].slice(0, 2000).filter(element =>
            element.style.transform && visible(element)).length,
        platformMessage: text.match(/(?:WebGL\s*2?|WebGPU|WebXR|AR|VR) (?:is )?(?:NOT SUPPORTED|unavailable|not available)[^\n]*/i)?.[0] || "",
        title: document.title,
    };
}

/**
 * @brief Confirm the page produced clean render and screenshot evidence.
 * @param {object} result Recorded page navigation and render outcome.
 * @return {boolean} True when the browser has a complete reference for the example.
 */
function ReferencePassed(result) {
    const rendered = ["rendered", "dom-rendered", "worker-canvas", "video-rendered"];
    return rendered.includes(result.status) && !!result.screenshot && result.failures.length === 0;
}

/**
 * @brief Check one official page and capture its first settled viewport.
 * @param {import("playwright").BrowserContext} context Discarded after completing one lane.
 * @param {{id: string, group: string, href: string}} example Pinned manifest entry.
 * @param {string} frames Absolute directory for screenshot evidence.
 * @return {Promise<object>} Load, render and resource evidence for this example.
 */
async function AuditPage(context, example, frames) {
    const started = performance.now();
    const page = await context.newPage();
    const failures = [];
    const active = new Set();
    const error = (category, value) => {
        // Query strings can contain tracking identifiers or signed asset parameters.
        const message = String(value).replace(/(https?:\/\/[^\s?#]+)\?[^\s]*/g, "$1").slice(0, 260);
        if (failures.length < 12 && !failures.some(entry => entry.message === message)) {
            failures.push({ category, message });
        }
    };
    page.on("pageerror", failure => error("script", failure.message));
    page.on("console", message => {
        if (message.type() === "error" && !message.text().startsWith("INFO:")) error("console", message.text());
    });
    page.on("crash", () => error("browser", "The example renderer crashed"));
    page.on("request", request => {
        if (!["media", "websocket", "eventsource"].includes(request.resourceType())) active.add(request);
    });
    page.on("requestfinished", request => active.delete(request));
    page.on("requestfailed", request => {
        active.delete(request);
        const reason = request.failure()?.errorText;
        if (reason && reason !== "net::ERR_ABORTED") error("resource", `${reason} ${request.url()}`);
    });
    page.on("response", response => {
        if (response.status() >= 400) error("http", `${response.status()} ${response.url()}`);
    });
    let status = "navigation-error";
    let evidence = {};
    let screenshot = null;
    let sceneCapture;
    let initiated = false;
    try {
        const response = await page.goto(example.href, { waitUntil: "domcontentloaded", timeout: 12000 });
        if (!response?.ok()) {
            error("navigation", `Document returned ${response?.status() ?? "no response"}`);
        } else {
            status = "no-render-evidence";
            const deadline = performance.now() + settleLimit;
            let stable = 0;
            while (performance.now() < deadline) {
                evidence = await page.evaluate(ReadEvidence);
                // Stats can draw into Canvas2D before the first asynchronous GPU submission.
                // Do not mistake that overlay for the output of a GPU example.
                const gpuExample = /^(webgl|webgpu)_/.test(example.id);
                const drew = evidence.webgl || evidence.webgpu || (!gpuExample && evidence.canvas2d);
                const hasScene = evidence.vector > 1 || evidence.transformed > 2;
                if (!initiated && !drew && !hasScene) {
                    // This effect starts behind a photosensitivity notice. Only capture a still frame.
                    const starts = example.id === "webgl_postprocessing_glitch"
                        ? /^okay$/i : /^(start|play|start example|click to (start|play))$/i;
                    const start = page.getByRole("button", {
                        name: starts,
                    }).first();
                    if (await start.isVisible().catch(() => false)) {
                        await start.click({ timeout: 500 }).then(() => { initiated = true; }).catch(() => {});
                    }
                }
                if (evidence.platformMessage) status = "platform-required";
                else if (drew) status = "rendered";
                else if (evidence.visibleVideos) status = "video-rendered";
                else if (hasScene) status = "dom-rendered";
                else if (evidence.workers && evidence.canvases) status = "worker-canvas";
                const observed = ["rendered", "dom-rendered", "worker-canvas", "video-rendered",
                    "platform-required"].includes(status) && (!gpuExample || drew ||
                    evidence.workers || evidence.platformMessage);
                stable = observed && active.size === 0 ? stable + 1 : 0;
                if (stable >= 2 || (failures.some(item => item.category === "script") && active.size === 0)) break;
                await new Promise(resolve => setTimeout(resolve, 160));
            }
            if (status === "no-render-evidence" && failures.some(entry => entry.category === "script")) {
                status = "startup-error";
            }
            if (["rendered", "dom-rendered", "worker-canvas", "video-rendered"].includes(status) &&
                (evidence.lost || failures.length || active.size)) {
                status = "rendered-with-issues";
            }
        }
        const capture = example.id + ".jpg";
        await page.screenshot({ path: resolve(frames, capture), type: "jpeg", quality: 72,
            timeout: Math.min(30000, Math.max(4000, settleLimit)) })
            .then(() => { screenshot = capture; }).catch(failure => error("screenshot", failure.message));
        if (args["scene-output"]) {
            sceneCapture = await SaveScene(page, example.id, args["scene-output"], resolve(output, "reference"));
        }
    } catch (failure) {
        error("navigation", failure.message.split("\n")[0]);
    } finally {
        await page.close({ runBeforeUnload: false }).catch(() => {});
    }
    return { ...example, status, evidence, failures, initiated, screenshot, sceneCapture, pendingResources: active.size,
        seconds: Number(((performance.now() - started) / 1000).toFixed(2)) };
}

const output = resolve(args.output);
const frames = resolve(output, "frames");
await mkdir(frames, { recursive: true });
const root = args.site ? await realpath(args.site) : null;
const manifest = await readFile(args.manifest || resolve(root, "examples/files.json"), "utf8");
const examples = JSON.parse(manifest);
const manifestSha256 = createHash("sha256").update(manifest).digest("hex");
const seen = new Set();
const entries = [];
for (const [group, identifiers] of Object.entries(examples)) {
    for (const id of identifiers) {
        if (!/^[a-zA-Z0-9_-]+$/.test(id) || seen.has(id)) {
            throw new Error(`Invalid or repeated example identifier ${id}`);
        }
        seen.add(id);
        if (!args.select || args.select.includes(id)) entries.push({ id, group });
    }
}
if (args.select?.some(id => !seen.has(id))) throw new Error("A selected id is outside the official manifest");

const journal = resolve(output, "examples.jsonl");
const resumed = args.resume ? await readFile(journal, "utf8").catch(() => "") : "";
const completed = new Map(resumed.trim().split("\n").filter(Boolean).map(line => {
    const entry = JSON.parse(line);
    return [entry.id, entry];
}));
if (!args.resume) await writeFile(journal, "");

const load = createRequire(import.meta.url);
const { chromium } = load(process.env.NXR_PLAYWRIGHT_MODULE || "playwright");
const server = root ? await StartExampleServer(root) : undefined;
const base = args["example-base"] || `http://127.0.0.1:${server.address().port}/examples/`;
let browser;
try {
    const angle = process.env.NXR_REFERENCE_ANGLE || (process.platform === "darwin" ? "metal" : "");
    browser = await chromium.launch({
        executablePath: process.env.NXR_CHROMIUM,
        headless: true,
        args: [...(angle ? ["--use-gl=angle", "--use-angle=" + angle] : []), "--enable-unsafe-webgpu",
            "--autoplay-policy=no-user-gesture-required", "--use-fake-device-for-media-stream",
            "--use-fake-ui-for-media-stream"],
    });
    const pending = entries.filter(example => {
        if (args["nerion-scope"] && KnownExclusion(example)) return false;
        const existing = completed.get(example.id);
        if (existing && args["scene-output"] && !existing.sceneCapture) return true;
        if (existing && args["scene-output"] && args["retry-failed"]) {
            return !existing.sceneCapture.length;
        }
        if (existing && args["retry-failed"] && /^(webgl|webgpu)_/.test(example.id) &&
            !existing.evidence.webgl && !existing.evidence.webgpu && !existing.evidence.workers) return true;
        if (existing && args["retry-failed"] && !ReferencePassed(existing) &&
            (!args["nerion-scope"] || !ObservedExclusion(existing.evidence))) return true;
        // Older journals can still prove GPU draws. Collect visible media evidence
        // when a resumed page's renderer could not be established by those draws.
        return !existing || (args["nerion-scope"] && !existing.evidence.webgl &&
            !existing.evidence.webgpu && !Number.isInteger(existing.evidence.visibleVideos));
    });
    let next = 0;
    const lane = async () => {
        const context = await browser.newContext({ viewport: { width: 640, height: 432 }, deviceScaleFactor: 1 });
        await context.addInitScript(InstallRenderEvidence);
        if (args["scene-output"]) await context.addInitScript(ObserveScenes);
        try {
            while (next < pending.length) {
                const example = pending[next++];
                const result = await AuditPage(context, {
                    ...example, href: new URL(example.id + ".html", base).href,
                }, frames);
                await appendFile(journal, JSON.stringify(result) + "\n");
                completed.set(example.id, result);
                console.log(`[${completed.size}/${entries.length}] ${example.id} ${result.status} ${result.seconds}s`);
            }
        } finally {
            await context.close();
        }
    };
    await Promise.all(Array.from({ length: Math.min(jobCount, pending.length) }, lane));
    const results = entries.map(entry => {
        const known = args["nerion-scope"] && KnownExclusion(entry);
        if (known) return { ...entry, status: "skipped", exclusion: known, evidence: {}, failures: [] };
        const result = completed.get(entry.id);
        const exclusion = args["nerion-scope"] ? ObservedExclusion(result.evidence) : null;
        return exclusion ? { ...result, exclusion } : result;
    });
    const summary = {};
    const exclusions = {};
    const issues = [];
    for (const result of results) {
        summary[result.status] = (summary[result.status] ?? 0) + 1;
        if (result.exclusion) {
            exclusions[result.exclusion] = (exclusions[result.exclusion] ?? 0) + 1;
            continue;
        }
        // A screenshot error occurs after page classification. Include it in the strict gate.
        if (!ReferencePassed(result)) {
            issues.push(result.id);
        }
    }
    await writeFile(resolve(output, "examples.json"), JSON.stringify({
        browser: browser.version(), manifestSha256,
        scope: args["nerion-scope"] ? "nerion" : "all",
        summary, exclusions, results,
    }, null, 2));
    if (args.strict && issues.length) {
        const inScope = results.filter(result => !result.exclusion).length;
        console.error(`Browser reference did not pass ${issues.length} of ${inScope} in-scope examples`);
        console.error(issues.join(", "));
        process.exitCode = 1;
    }
} finally {
    await browser?.close();
    server?.close();
}
