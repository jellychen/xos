/**
 * @file three-official-acceptance.mjs
 * @brief Gate original example coverage, cross-backend pixels and complete-frame speedup.
 */

import { spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { mkdir, mkdtemp, readFile, rm, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { dirname, join, relative, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { parseArgs } from "node:util";
import { KnownExclusion, ObservedExclusion } from "./three-example-scope.mjs";

import { OfficialCoverage, OfficialImageIndex } from "./three-official-coverage.mjs";
import { OfficialExampleFrames } from "./three-official-example.mjs";

const { values: args } = parseArgs({
    options: {
        site: { type: "string" },
        "render-tests": { type: "string" },
        "baseline-render-tests": { type: "string" },
        "d3d12-render-tests": { type: "string" },
        backends: { type: "string" },
        "browser-report": { type: "string" },
        "angle-dir": { type: "string" },
        example: { type: "string" },
        images: { type: "string" },
        "pixels-only": { type: "boolean" },
        "minimum-speedup": { type: "string", default: "3" },
        output: { type: "string" },
    },
});
if (!args.site || !args["render-tests"] || !args["browser-report"] || !args.output) {
    throw new Error("Use --site THREE_R187 --render-tests BINARY --browser-report JSON " +
        "--output JSON [--angle-dir DIRECTORY] [--baseline-render-tests BINARY] " +
        "[--backends metal,gles,vulkan,d3d12] [--d3d12-render-tests FILE] [--example ID] [--minimum-speedup RATIO] [--images DIRECTORY] [--pixels-only]");
}
const pixelsOnly = args["pixels-only"] === true;
const minimumSpeedup = Number(args["minimum-speedup"]);
if (!Number.isFinite(minimumSpeedup) || minimumSpeedup < 3) {
    throw new Error("The minimum frame speedup must be a finite ratio of at least 3");
}

if (pixelsOnly && args["baseline-render-tests"]) {
    throw new Error("Native performance baseline timing requires the full acceptance run");
}

const site = resolve(args.site);
const binary = resolve(args["render-tests"]);
const baselineBinary = args["baseline-render-tests"] ? resolve(args["baseline-render-tests"]) : null;
const comparator = fileURLToPath(new URL("./three-reference.mjs", import.meta.url));
const poseComparator = fileURLToPath(new URL("./three-official-soldier-pose.mjs", import.meta.url));
const audit = JSON.parse(await readFile(args["browser-report"], "utf8"));
const manifest = await readFile(join(site, "examples/files.json"));
const manifestSha256 = createHash("sha256").update(manifest).digest("hex");
const r187ManifestSha256 = "5e518c4631e06ba21da8d491833e3c0b5e027959d194d32db1bb57e4269beb8b";
const official = Object.entries(JSON.parse(manifest)).flatMap(([group, ids]) =>
    ids.map(id => ({ id, group })));
const byId = new Map(audit.results.map(entry => [entry.id, entry]));
if (manifestSha256 !== r187ManifestSha256 || audit.scope !== "nerion" ||
    audit.manifestSha256 !== manifestSha256 || audit.results.length !== official.length ||
    byId.size !== official.length || official.some(entry => !byId.has(entry.id))) {
    throw new Error("Run a complete --nerion-scope browser audit on the same official manifest");
}
for (const entry of official) {
    const recorded = byId.get(entry.id);
    const exclusion = KnownExclusion(entry) ?? ObservedExclusion(recorded.evidence);
    if ((recorded.exclusion ?? null) !== exclusion) {
        throw new Error(`Browser audit has an unsupported exclusion for ${entry.id}`);
    }
}

const fixtures = new Map([
    ["webgl_loader_texture_tga", {
        reference: "--official-texture-tga", native: "--official-texture-tga=" + join(site, "examples/textures") }],
    ["webgl_materials_texture_rotation", {
        reference: "--official-texture-rotation", native: "--official-texture-rotation=" + join(site, "examples/textures") }],
    ["webgl_buffergeometry_attributes_none", {
        reference: "--official-buffer-procedural", native: "--official-buffer-procedural" }],
    ["webgl_buffergeometry", {
        reference: "--official-buffer-alpha", native: "--official-buffer-alpha" }],
    ["webgl_buffergeometry_uint", {
        reference: "--official-buffer-uint", native: "--official-buffer-uint" }],
    ["webgl_buffergeometry_indexed", {
        reference: "--official-buffer-indexed", native: "--official-buffer-indexed" }],
    ["webgl_buffergeometry_points", {
        reference: "--official-buffer-points", native: "--official-buffer-points" }],
    ["webgl_buffergeometry_points_interleaved", {
        reference: "--official-buffer-interleaved", native: "--official-buffer-interleaved" }],
    ["webgl_morphtargets", {
        reference: "--official-morph-box", native: "--official-morph-box" }],
    ["webgl_morphtargets_sphere", {
        reference: "--official-morph-sphere", native: "--official-morph-sphere=" + join(site, "examples") }],
    ["webgl_animation_skinning_morph", {
        reference: "--official-morph-robot", native: "--official-morph-robot=" + join(site, "examples") }],
    ["webgl_morphtargets_face", {
        reference: "--official-morph-face", native: "--official-morph-face=" + join(site, "examples") }],
    ["webgl_camera_array", {
        reference: "--official-camera-array", native: "--official-camera-array" }],
    ["webgl_helpers", {
        reference: "--official-helpers",
        native: "--official-helpers=" + join(site, "examples/models/gltf/LeePerrySmith/LeePerrySmith.glb") }],
    ["webgl_animation_multiple", {
        reference: "--official-animation-multiple",
        native: "--official-animation-multiple=" + join(site, "examples/models/gltf/Soldier.glb") }],
    ["webgl_loader_obj", {
        reference: "--official-obj",
        native: "--official-obj=" + join(site, "examples/models/obj/male02/male02.obj") }],
    ["webgl_postprocessing_afterimage", {
        reference: "--official-afterimage", native: "--official-afterimage" }],
    ["webgl_morphtargets_horse", {
        reference: "--official-horse",
        native: "--official-horse=" + join(site, "examples/models/gltf/Horse.glb") }],
    ["webgl_loader_gltf_instancing", {
        reference: "--official-gltf-instancing",
        native: "--official-gltf-instancing=" + join(site, "examples") }],
    ["webgl_loader_gltf_avif", {
        reference: "--official-gltf-avif",
        native: "--official-gltf-avif=" + join(site, "examples/models/gltf/AVIFTest/forest_house.glb") }],
    ["webgl_instancing_morph", {
        reference: "--official-instancing-morph",
        native: "--official-instancing-morph=" + join(site, "examples/models/gltf/Horse.glb") }],
    ["webgl_instancing_dynamic", {
        reference: "--official-instancing-dynamic",
        native: "--official-instancing-dynamic=" + join(site, "examples/textures/edge3.jpg") }],
    ["webgl_instancing_performance", {
        reference: "--official-instancing-performance",
        native: "--official-instancing-performance=" +
            join(site, "examples/models/json/suzanne_buffergeometry.json") }],
    ["webgl_geometry_cube", { reference: "--official-cube",
        native: "--official-cube=" + join(site, "examples/textures/crate.gif") }],
    ["webgl_lights_rectarealight", {
        reference: "--official-rect-area", native: "--official-rect-area" }],
    ["webgl_materials_physical_transmission", {
        reference: "--official-transmission",
        native: "--official-transmission=" +
            join(site, "examples/textures/equirectangular/royal_esplanade_2k.hdr.jpg") }],
    ["webgl_loader_gltf_transmission", {
        reference: "--official-gltf-transmission",
        native: "--official-gltf-transmission=" + join(site, "examples") }],
    ["webgl_loader_gltf_anisotropy", {
        reference: "--official-gltf-anisotropy",
        native: "--official-gltf-anisotropy=" + join(site, "examples") }],
    ["webgl_loader_gltf_iridescence", {
        reference: "--official-gltf-iridescence",
        native: "--official-gltf-iridescence=" + join(site, "examples") }],
    ["webgl_loader_gltf_dispersion", {
        reference: "--official-gltf-dispersion",
        native: "--official-gltf-dispersion=" + join(site, "examples") }],
    ["webgl_loader_gltf_sheen", {
        reference: "--official-gltf-sheen",
        native: "--official-gltf-sheen=" + join(site, "examples") }],
    ["webgl_animation_skinning_blending", {
        reference: "--official-soldier",
        skin: true,
        native: "--official-soldier=" + join(site, "examples/models/gltf/Soldier.glb") }],
]);
if (args.example && (!fixtures.has(args.example) || !byId.has(args.example) ||
    byId.get(args.example).exclusion)) {
    throw new Error("Select an in-scope example with a registered native fixture");
}
const d3d12Binary = args["d3d12-render-tests"] ? resolve(args["d3d12-render-tests"]) : null;
const supported = ["metal", "gles", "vulkan", "d3d12"];
const backends = args.backends !== undefined ? args.backends.split(",") :
    d3d12Binary ? supported : supported.slice(0, 3);
if (backends.some(name => !supported.includes(name)) || new Set(backends).size !== backends.length ||
    (d3d12Binary && !backends.includes("d3d12"))) {
    throw new Error("Choose unique backends from " + supported.join(","));
}
// A remote or compatibility runner cannot establish a same-device performance ratio.
if (d3d12Binary && !pixelsOnly) {
    throw new Error("Use --pixels-only with a separate D3D12 runner. Time native Windows with --backends d3d12");
}
const orders = [
    [...backends, "chrome"],
    ["chrome", ...backends.toReversed()],
    [...backends.slice(1, 2), "chrome", backends[0], ...backends.slice(2)],
];
const profileStages = new Map([
    ["scene update + plan", "scenePlan"], ["prepare", "prepare"], ["encode", "encode"],
    ["submit", "submit"], ["wait", "wait"], ["GPU render", "gpuRender"],
]);
const softwareDriver = /SwiftShader|llvmpipe|lavapipe|software rasterizer/i;
const env = { ...process.env, NXR_REFERENCE_ANGLE: process.env.NXR_REFERENCE_ANGLE ??
    (process.platform === "darwin" ? "metal" : process.platform === "win32" ? "d3d11" : "swiftshader") };
delete env.NXR_REFERENCE_MORPH_NO_SHADOWS;
delete env.NXR_REFERENCE_LINEAR_RESOLVE;
delete env.NXR_REFERENCE_SPATIAL_QUALITY;
// Screenshot/export variables must stay outside the measured browser invocation.
delete env.NXR_REFERENCE_PPM;

const scratch = await mkdtemp(join(tmpdir(), "nerion-official-acceptance-"));

/**
 * @brief Run a bounded capture or benchmark job and collect its evidence.
 * @param {string} command Executable to call directly.
 * @param {string[]} parameters Arguments passed without shell interpolation.
 * @param {object} environment Child environment, including any capture-only options.
 * @return {{passed: boolean, log: string}} Exit result and combined diagnostics.
 */
function Run(command, parameters, environment = env) {
    const result = spawnSync(command, parameters, { env: environment, encoding: "utf8", timeout: 120000 });
    const log = [result.stdout, result.stderr, result.error?.message]
        .filter(Boolean).join("").replaceAll(scratch + "/", "");
    return { passed: result.status === 0, log };
}

/**
 * @brief Extract one complete-frame benchmark result from the current executable.
 * @param {{passed: boolean, log: string}} result Child execution evidence.
 * @return {?object} Complete-frame times, driver and any independent native phase timings.
 */
function ParseTiming(result) {
    if (!result.passed) return null;
    const match = /Update to GPU completion p50 (\d+\.\d+) ms, p95 (\d+\.\d+) ms \(100 frames\)/.exec(result.log);
    if (!match) return null;
    const p50Ms = Number(match[1]);
    const p95Ms = Number(match[2]);
    if (!(p50Ms > 0 && p95Ms >= p50Ms)) return null;
    const phases = {};
    // Native phases come from a separate instrumented run. The GPU render interval overlaps wait.
    for (const [, label, median, tail] of result.log.matchAll(
        /^  (.+) p50 (\d+\.\d+) ms, p95 (\d+\.\d+) ms$/gm)) {
        const stage = profileStages.get(label);
        if (stage && Number(tail) >= Number(median)) {
            phases[stage] = { p50Ms: Number(median), p95Ms: Number(tail) };
        }
    }
    const pipelines = /^Forward pipeline builds after warmup (\d+), resident (\d+)$/m.exec(result.log);
    return {
        p50Ms, p95Ms,
        driver: /^(?:Reference WebGL renderer:|Graphics driver) (.+)$/m.exec(result.log)?.[1] ?? "",
        phases,
        forwardPipelines: pipelines ? { built: Number(pipelines[1]), resident: Number(pipelines[2]) } : null,
    };
}

/**
 * @brief Summarize each percentile independently across the three interleaved rounds.
 * @param {(object|null)[]} rounds Times in milliseconds for each completed round.
 * @return {?{p50Ms: number, p95Ms: number}} Median percentiles, or null if a round is missing.
 */
function MedianTiming(rounds) {
    if (rounds.some(round => !round)) return null;
    const middle = metric => rounds.map(round => round[metric]).sort((a, b) => a - b)[1];
    return { p50Ms: middle("p50Ms"), p95Ms: middle("p95Ms") };
}

/**
 * @brief Compute the frame-time ratio using medians of three interleaved rounds.
 * @param {object[]} web Completed Chrome rounds.
 * @param {object[]} native Completed native rounds.
 * @return {?{p50: number, p95: number}} Browser divided by native for each metric.
 */
function Speedup(web, native) {
    const reference = MedianTiming(web);
    const renderer = MedianTiming(native);
    if (!reference || !renderer) return null;
    return {
        p50: reference.p50Ms / renderer.p50Ms,
        p95: reference.p95Ms / renderer.p95Ms,
    };
}

/**
 * @brief Compare paired native runs on matching hardware, retaining both frame percentiles.
 * @param {object[]} baseline Previous binary's results in alternating execution order.
 * @param {object[]} candidate Current binary's results in matching round order.
 * @param {string} backend Native API used for both runs.
 * @return {?object} Ratios and paired directions, or null when the evidence cannot be compared.
 */
function CompareNativeRuns(baseline, candidate, backend) {
    const speedup = Speedup(baseline, candidate);
    if (!speedup || candidate.some((run, index) =>
        run.driver !== baseline[index].driver || softwareDriver.test(run.driver) ||
        (backend !== "metal" && !run.driver))) {
        return null;
    }
    const direction = (metric) => {
        const deltas = candidate.map((run, i) => baseline[i][metric] - run[metric]);
        if (deltas.every(delta => delta > 0)) return "improved";
        if (deltas.every(delta => delta < 0)) return "regressed";
        if (deltas.every(delta => delta === 0)) return "unchanged";
        return "mixed";
    };
    return {
        p50: { speedup: speedup.p50, direction: direction("p50Ms") },
        p95: { speedup: speedup.p95, direction: direction("p95Ms") },
    };
}

/**
 * @brief Verify the requested native paths against an original page and measure complete frames.
 * @param {{reference: string, native: string, skin?: boolean}} fixture Scene and pose checks.
 * @param {string} id Official manifest entry naming the output directory.
 * @return {Promise<object>} Capture logs, timing rounds and explicit gate results.
 */
async function VerifyFixture(fixture, id) {
    const driverArgs = args["angle-dir"] ? ["--angle-dir=" + resolve(args["angle-dir"])] : [];
    const native = (executable, backend, ...extra) => Run(
        backend === "d3d12" && d3d12Binary ? d3d12Binary : executable,
        ["--backend=" + backend, ...(backend === "gles" ? driverArgs : []), fixture.native, ...extra]);
    const browser = (flag, ...extra) => Run(process.execPath, [comparator, site, flag, ...extra]);
    let skin = null;
    if (fixture.skin) {
        const directory = join(scratch, "soldier-pose");
        await mkdir(directory);
        const exported = Run(binary, [fixture.native, "--skin-state=" + directory]);
        skin = exported.passed ? Run(process.execPath, [poseComparator, site, directory]) : exported;
    }
    const captures = backends.map(backend => join(scratch, backend + ".ppm"));
    /*
     * Reused names must never let a successful process with missing output
     * receive credit for the previous example's pixels.
     */
    await Promise.all(captures.map(path => rm(path, { force: true })));
    const captureRuns = backends.map((backend, i) => native(binary, backend, "--output=" + captures[i]));
    const available = captures.filter((_, i) => captureRuns[i].passed);
    const stock = join(scratch, "three.ppm");
    // Each fixture must produce its own reference even if a prior page captured the same poses.
    await rm(stock, { force: true });
    const pixels = Run(process.execPath, [comparator, site, fixture.reference, ...available],
        { ...env, NXR_REFERENCE_SPATIAL_QUALITY: pixelsOnly ? "0" : "1", NXR_REFERENCE_PPM: stock });
    pixels.passed &&= available.length === backends.length;
    let images = null;
    if (args.images) {
        const directory = resolve(args.images, id);
        const ticks = OfficialExampleFrames(fixture.reference.slice("--official-".length));
        const exported = Run(process.env.NXR_TEST_PYTHON ?? "python3", [
            fileURLToPath(new URL("./write-official-images.py", import.meta.url)), directory,
            JSON.stringify(ticks), stock, "--backends", backends.join(","), ...available]);
        images = exported.passed ? {
            directory: relative(dirname(resolve(args.output)), directory),
            frames: JSON.parse(exported.log),
        } : { error: exported.log };
        pixels.passed &&= exported.passed;
    }
    const comparisons = new Map(Array.from(pixels.log.matchAll(/^Official pixel comparison (.+)$/gm),
        match => { const entry = JSON.parse(match[1]); return [entry.backend, entry]; }));
    const pixelsByBackend = Object.fromEntries(backends.map((backend, i) =>
        [backend, captureRuns[i].passed ? comparisons.get(backend) ?? null : null]));
    // Require structured per-pose evidence, even when a capture process exits successfully.
    pixels.passed &&= backends.every(backend => pixelsByBackend[backend]?.passed === true);
    if (pixelsOnly) {
        return { captures: captureRuns, pixels, pixelsByBackend, images, skin };
    }

    const measured = /^Official spatial quality (.+)$/m.exec(pixels.log);
    const spatialQuality = measured ? JSON.parse(measured[1]) : null;
    const qualityByBackend = Object.fromEntries(backends.map(backend => {
        const errors = spatialQuality?.native[backend];
        const stock = spatialQuality?.chrome;
        if (!errors?.length || errors.length !== stock?.length ||
            errors.length !== spatialQuality.frames.length ||
            ![...errors, ...stock].every(error => Number.isFinite(error) && error >= 0)) {
            return [backend, "unverified"];
        }
        // Require a measurable reduction on every captured pose. Track near-ties separately.
        const gain = errors.map((error, i) => stock[i] - error);
        const band = stock.map(error => Math.max(1e-6, 0.01 * error));
        if (gain.every((value, i) => value > band[i])) return [backend, "improved"];
        if (gain.some((value, i) => value < -band[i])) return [backend, "regressed-pose"];
        return [backend, "within-band-or-partial"];
    }));
    const qualityPassed = backends.every(backend => qualityByBackend[backend] === "improved");
    const baselineCaptures = baselineBinary ? backends.map(backend =>
        join(scratch, "baseline-" + backend + ".ppm")) : null;
    const baselineCaptureRuns = baselineCaptures ? backends.map((backend, i) =>
        native(baselineBinary, backend, "--output=" + baselineCaptures[i])) : null;
    const baselinePixels = baselineCaptureRuns ? (baselineCaptureRuns.every(run => run.passed)
        ? browser(fixture.reference, ...baselineCaptures)
        : { passed: false, log: "Baseline native capture failed" }) : null;

    const runs = Object.fromEntries(["chrome", ...backends].map(backend => [backend, []]));
    const baselineRuns = baselineBinary ? Object.fromEntries(backends.map(backend => [backend, []])) : null;
    for (const [round, order] of orders.entries()) {
        for (const backend of order) {
            if (backend === "chrome") {
                runs.chrome.push(browser(fixture.reference + "-bench"));
                continue;
            }
            // Pair the native runs, reversing their order between rounds to expose timing drift.
            const beforeFirst = baselineRuns && (round + backends.indexOf(backend)) % 2 === 0;
            if (beforeFirst) baselineRuns[backend].push(native(baselineBinary, backend));
            runs[backend].push(native(binary, backend));
            if (baselineRuns && !beforeFirst) baselineRuns[backend].push(native(baselineBinary, backend));
        }
    }
    const timings = Object.fromEntries(Object.entries(runs).map(([name, rounds]) => [name, rounds.map(ParseTiming)]));
    const speedup = Object.fromEntries(backends.map(backend => [backend, Speedup(timings.chrome, timings[backend])]));
    const browserTime = MedianTiming(timings.chrome);
    const frameBudgetMs = browserTime ? {
        p50: browserTime.p50Ms / minimumSpeedup,
        p95: browserTime.p95Ms / minimumSpeedup,
    } : null;
    const phasesByBackend = Object.fromEntries(backends.map(backend => [backend,
        Object.fromEntries([...profileStages.values()].map(stage => [stage,
            MedianTiming(timings[backend].map(round => round?.phases[stage]))]))]));
    const baselineTimings = baselineRuns ? Object.fromEntries(backends.map(backend =>
        [backend, baselineRuns[backend].map(ParseTiming)])) : null;
    let baseline = null;
    if (baselineTimings) {
        const comparison = Object.fromEntries(backends.map(backend =>
            [backend, pixels.passed && baselinePixels.passed
                ? CompareNativeRuns(baselineTimings[backend], timings[backend], backend) : null]));
        const passedByBackend = Object.fromEntries(backends.map(backend => [backend,
            !!comparison[backend] && Object.values(comparison[backend]).every(metric =>
                metric.direction === "improved" || metric.direction === "unchanged")]));
        baseline = {
            captures: baselineCaptureRuns, pixels: baselinePixels, runs: baselineRuns,
            timings: baselineTimings, comparison, passedByBackend,
            passed: Object.values(passedByBackend).every(Boolean),
        };
    }
    const hardwareReference = timings.chrome.every(round => round?.driver && !softwareDriver.test(round.driver));
    const hardwareByBackend = Object.fromEntries(backends.map(backend => [backend,
        timings[backend].every(round => round && (backend === "metal" || round.driver) &&
            !softwareDriver.test(round.driver))]));
    const performanceByBackend = Object.fromEntries(backends.map(backend => {
        const ratio = speedup[backend];
        if (!ratio) return [backend, "missing-timing"];
        if (!hardwareReference || !hardwareByBackend[backend]) return [backend, "unverified-hardware"];
        return [backend,
            ratio.p50 >= minimumSpeedup && ratio.p95 >= minimumSpeedup ? "passed" : "below-target"];
    }));
    const hardwareNative = backends.every(backend => hardwareByBackend[backend]);
    const performancePassed = backends.every(backend => performanceByBackend[backend] === "passed");
    return {
        captures: captureRuns, pixels, pixelsByBackend, images, skin, runs, timings, speedup, frameBudgetMs, phasesByBackend,
        hardwareReference, hardwareNative, spatialQuality, qualityByBackend, qualityPassed,
        performanceByBackend, performancePassed, baseline,
    };
}

try {
    const results = [];
    const rendered = new Set(["rendered", "dom-rendered", "worker-canvas", "video-rendered"]);
    for (const { id } of official) {
        const reference = byId.get(id);
        if (reference.exclusion) {
            results.push({ id, exclusion: reference.exclusion });
            continue;
        }
        const referencePassed = rendered.has(reference.status) && !!(reference.screenshot ??
            reference.screenshotCaptured) && reference.failures.length === 0;
        const fixture = fixtures.get(id);
        const native = fixture && (!args.example || args.example === id) ? await VerifyFixture(fixture, id) : null;
        const visualPassed = referencePassed && !!native?.pixels.passed && (native.skin?.passed ?? true);
        const passed = visualPassed && (pixelsOnly ||
            (native.qualityPassed && native.performancePassed && (native.baseline?.passed ?? true)));
        results.push({ id, referencePassed, native, passed,
            visualStatus: native ? (native.pixels.passed ? "passed" : "failed") :
                (fixture ? "not-selected" : "missing-native-fixture") });
        if (native) {
            console.log(`${id} pixels ${native.pixels.passed ? "passed" : "failed"}`);
            if (native.skin) console.log(`  skin state ${native.skin.passed ? "passed" : "failed"}`);
            if (pixelsOnly) continue;
            for (const backend of backends) {
                const speedup = native.speedup[backend];
                console.log(`  ${backend} p50/p95 ${speedup
                    ? `${speedup.p50.toFixed(2)}×/${speedup.p95.toFixed(2)}×` : "unverified"} ` +
                    `(${native.performanceByBackend[backend]}, spatial ${native.qualityByBackend[backend]})`);
                if (native.baseline) {
                    const comparison = native.baseline.comparison[backend];
                    const row = comparison ? ["p50", "p95"].map(metric => {
                        const value = comparison[metric];
                        return `${metric} ${value.speedup.toFixed(3)}× (${value.direction})`;
                    }).join(", ") : "unverified";
                    console.log(`  ${backend} vs native baseline ${row}`);
                }
            }
        }
    }
    const scoped = results.filter(result => !result.exclusion);
    const passed = scoped.filter(result => result.passed).length;
    const referencePassed = scoped.filter(result => result.referencePassed).length;
    const summary = {
        inScope: scoped.length, referencePassed, passed,
        ...OfficialCoverage(scoped, backends, pixelsOnly),
        nativePixelsPassed: scoped.filter(result => result.native?.pixels.passed).length,
        nativeSpatialQualityPassed: scoped.filter(result => result.native?.qualityPassed).length,
        nativePerformancePassed: scoped.filter(result => result.native?.performancePassed).length,
        exclusions: Object.fromEntries(["xr", "video", "canvas2d"].map(reason =>
            [reason, results.filter(result => result.exclusion === reason).length])),
    };
    if (baselineBinary) {
        // Leave missing fixtures visible in both the coverage and the regression report.
        summary.baselineByBackend = Object.fromEntries(backends.map(backend => [backend,
            Object.fromEntries(["p50", "p95"].map(metric => {
                const counts = { improved: 0, regressed: 0, unchanged: 0, mixed: 0, unverified: 0 };
                for (const result of scoped) {
                    const state = result.native?.baseline?.comparison[backend]?.[metric]?.direction ?? "unverified";
                    counts[state]++;
                }
                return [metric, counts];
            }))]));
    }
    await mkdir(dirname(resolve(args.output)), { recursive: true });
    await writeFile(args.output, JSON.stringify({
        revision: "187", manifestSha256, backends, separateD3d12Runner: !!d3d12Binary, mode: pixelsOnly ? "pixels" : "full",
        minimumSpeedup: pixelsOnly ? null : minimumSpeedup,
        selectedExample: args.example ?? null, summary, results,
    }, null, 2) + "\n");
    if (args.images) {
        const root = resolve(args.images);
        await mkdir(root, { recursive: true });
        await writeFile(join(root, "index.md"), OfficialImageIndex(scoped, backends));
    }
    if (args.example) {
        const selected = scoped.find(result => result.id === args.example);
        console.log(`Selected example ${selected.passed ? "passed" : "failed"}; ` +
            `1 of ${scoped.length} in-scope examples measured in this report`);
        if (!selected.passed) process.exitCode = 1;
    } else {
        const baselineGate = baselineBinary ? " and the native baseline gate" : "";
        const criteria = pixelsOnly ? `${backends.length}-backend pixel gate` :
            `≥${minimumSpeedup}× performance and spatial quality gates${baselineGate}`;
        console.log(`Passed ${passed}/${scoped.length} in-scope examples with the ${criteria}`);
        if (passed !== scoped.length) process.exitCode = 1;
    }
} finally {
    await rm(scratch, { recursive: true, force: true });
}
