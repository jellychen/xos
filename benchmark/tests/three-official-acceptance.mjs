/**
 * @file three-official-acceptance.mjs
 * @brief Gate original example coverage, cross-backend pixels and complete-frame speedup.
 */

import { spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { mkdir, mkdtemp, readFile, rm, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { parseArgs } from "node:util";
import { KnownExclusion, ObservedExclusion } from "./three-example-scope.mjs";

const { values: args } = parseArgs({
    options: {
        site: { type: "string" },
        "render-tests": { type: "string" },
        "browser-report": { type: "string" },
        "angle-dir": { type: "string" },
        output: { type: "string" },
    },
});
if (!args.site || !args["render-tests"] || !args["browser-report"] || !args.output) {
    throw new Error("Use --site THREE_R187 --render-tests BINARY --browser-report JSON " +
        "--output JSON [--angle-dir DIRECTORY]");
}

const site = resolve(args.site);
const binary = resolve(args["render-tests"]);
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
    ["webgl_geometry_cube", { reference: "--official-cube",
        native: "--official-cube=" + join(site, "examples/textures/crate.gif") }],
    ["webgl_lights_rectarealight", {
        reference: "--official-rect-area", native: "--official-rect-area" }],
    ["webgl_animation_skinning_blending", {
        reference: "--official-soldier",
        skin: true,
        native: "--official-soldier=" + join(site, "examples/models/gltf/Soldier.glb") }],
]);
const backends = ["metal", "gles", "vulkan"];
const orders = [
    ["metal", "gles", "vulkan", "chrome"],
    ["chrome", "vulkan", "gles", "metal"],
    ["gles", "chrome", "metal", "vulkan"],
];
const threshold = 100;
const env = { ...process.env, NXR_REFERENCE_ANGLE: process.env.NXR_REFERENCE_ANGLE ??
    (process.platform === "darwin" ? "metal" : "swiftshader") };
// Screenshot/export variables must stay outside the measured browser invocation.
delete env.NXR_REFERENCE_PPM;

const scratch = await mkdtemp(join(tmpdir(), "nerion-official-acceptance-"));

/**
 * @brief Run a bounded capture or benchmark job and collect its evidence.
 * @param {string} command Executable to call directly.
 * @param {string[]} parameters Arguments passed without shell interpolation.
 * @return {{passed: boolean, log: string}} Exit result and combined diagnostics.
 */
function Run(command, parameters) {
    const result = spawnSync(command, parameters, { env, encoding: "utf8", timeout: 120000 });
    const log = [result.stdout, result.stderr, result.error?.message]
        .filter(Boolean).join("").replaceAll(scratch + "/", "");
    return { passed: result.status === 0, log };
}

/**
 * @brief Extract one complete-frame benchmark result from the current executable.
 * @param {{passed: boolean, log: string}} result Child execution evidence.
 * @return {?{p50Ms: number, p95Ms: number, driver: string}} Valid result or null on failure.
 */
function ParseTiming(result) {
    if (!result.passed) return null;
    const match = /Update to GPU completion p50 (\d+\.\d+) ms, p95 (\d+\.\d+) ms \(100 frames\)/.exec(result.log);
    if (!match) return null;
    const p50Ms = Number(match[1]);
    const p95Ms = Number(match[2]);
    if (!(p50Ms > 0 && p95Ms >= p50Ms)) return null;
    return {
        p50Ms, p95Ms,
        driver: /^(?:Reference WebGL renderer:|Graphics driver) (.+)$/m.exec(result.log)?.[1] ?? "",
    };
}

/**
 * @brief Compute the frame-time ratio using medians of three interleaved rounds.
 * @param {object[]} web Completed Chrome rounds.
 * @param {object[]} native Completed native rounds.
 * @return {?{p50: number, p95: number}} Browser divided by native for each metric.
 */
function Speedup(web, native) {
    if (web.some(round => !round) || native.some(round => !round)) return null;
    const middle = (rounds, metric) => rounds.map(round => round[metric]).sort((a, b) => a - b)[1];
    return {
        p50: middle(web, "p50Ms") / middle(native, "p50Ms"),
        p95: middle(web, "p95Ms") / middle(native, "p95Ms"),
    };
}

/**
 * @brief Verify all three native paths against an original page and measure complete frames.
 * @param {{reference: string, native: string, skin?: boolean}} fixture Scene and pose checks.
 * @return {Promise<object>} Capture logs, timing rounds and explicit gate results.
 */
async function VerifyFixture(fixture) {
    const driverArgs = args["angle-dir"] ? ["--angle-dir=" + resolve(args["angle-dir"])] : [];
    const native = (backend, ...extra) => Run(binary,
        ["--backend=" + backend, ...driverArgs, fixture.native, ...extra]);
    const browser = (flag, ...extra) => Run(process.execPath, [comparator, site, flag, ...extra]);
    let skin = null;
    if (fixture.skin) {
        const directory = join(scratch, "soldier-pose");
        await mkdir(directory);
        const exported = Run(binary, [fixture.native, "--skin-state=" + directory]);
        skin = exported.passed ? Run(process.execPath, [poseComparator, site, directory]) : exported;
    }
    const captures = backends.map(backend => join(scratch, backend + ".ppm"));
    const captureRuns = backends.map((backend, i) => native(backend, "--output=" + captures[i]));
    const pixels = captureRuns.every(run => run.passed)
        ? browser(fixture.reference, ...captures) : { passed: false, log: "Native capture failed" };

    const runs = { chrome: [], metal: [], gles: [], vulkan: [] };
    for (const order of orders) {
        for (const backend of order) {
            runs[backend].push(backend === "chrome" ? browser(fixture.reference + "-bench") : native(backend));
        }
    }
    const timings = Object.fromEntries(Object.entries(runs).map(([name, rounds]) => [name, rounds.map(ParseTiming)]));
    const speedup = Object.fromEntries(backends.map(backend => [backend, Speedup(timings.chrome, timings[backend])]));
    const softwareDriver = /SwiftShader|llvmpipe|lavapipe|software rasterizer/i;
    const hardwareReference = timings.chrome.every(round => round?.driver && !softwareDriver.test(round.driver));
    const hardwareByBackend = Object.fromEntries(backends.map(backend => [backend,
        timings[backend].every(round => round && (backend === "metal" || round.driver) &&
            !softwareDriver.test(round.driver))]));
    const performanceByBackend = Object.fromEntries(backends.map(backend => {
        const ratio = speedup[backend];
        if (!ratio) return [backend, "missing-timing"];
        if (!hardwareReference || !hardwareByBackend[backend]) return [backend, "unverified-hardware"];
        return [backend, ratio.p50 > threshold && ratio.p95 > threshold ? "passed" : "below-target"];
    }));
    const hardwareNative = backends.every(backend => hardwareByBackend[backend]);
    const performancePassed = backends.every(backend => performanceByBackend[backend] === "passed");
    return {
        captures: captureRuns, pixels, skin, runs, timings, speedup, hardwareReference, hardwareNative,
        performanceByBackend, performancePassed,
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
        const native = fixture ? await VerifyFixture(fixture) : null;
        const passed = referencePassed && !!native?.pixels.passed && !!native?.performancePassed &&
            (native.skin?.passed ?? true);
        results.push({ id, referencePassed, native, passed });
        if (native) {
            console.log(`${id} pixels ${native.pixels.passed ? "passed" : "failed"}`);
            if (native.skin) console.log(`  skin state ${native.skin.passed ? "passed" : "failed"}`);
            for (const backend of backends) {
                const speedup = native.speedup[backend];
                console.log(`  ${backend} p50/p95 ${speedup
                    ? `${speedup.p50.toFixed(2)}×/${speedup.p95.toFixed(2)}×` : "unverified"} ` +
                    `(${native.performanceByBackend[backend]})`);
            }
        }
    }
    const scoped = results.filter(result => !result.exclusion);
    const passed = scoped.filter(result => result.passed).length;
    const referencePassed = scoped.filter(result => result.referencePassed).length;
    const nativeImplemented = scoped.filter(result => result.native).length;
    const nativePixelsPassed = scoped.filter(result => result.native?.pixels.passed).length;
    // A measured speedup only counts toward coverage with a valid reference and visual match.
    const passedByBackend = Object.fromEntries(backends.map(backend => [backend,
        scoped.filter(result => result.referencePassed && result.native?.pixels.passed &&
            (result.native.skin?.passed ?? true) &&
            result.native.performanceByBackend[backend] === "passed").length]));
    const summary = {
        inScope: scoped.length, referencePassed, nativeImplemented, nativePixelsPassed, passed,
        missingNativeComparison: scoped.length - nativeImplemented, passedByBackend,
        exclusions: Object.fromEntries(["xr", "video", "canvas2d"].map(reason =>
            [reason, results.filter(result => result.exclusion === reason).length])),
    };
    await mkdir(dirname(resolve(args.output)), { recursive: true });
    await writeFile(args.output, JSON.stringify({
        revision: "187", manifestSha256, minimumSpeedupExclusive: threshold, summary, results,
    }, null, 2) + "\n");
    console.log(`Passed ${passed}/${scoped.length} in-scope examples including the >${threshold}× performance gate`);
    if (passed !== scoped.length) process.exitCode = 1;
} finally {
    await rm(scratch, { recursive: true, force: true });
}
