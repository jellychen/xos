// Runs the installed SDK against WASI Preview 1 with and without filesystem access.
const { mkdirSync, mkdtempSync, readFileSync, rmSync } = require("node:fs");
const { tmpdir } = require("node:os");
const { join } = require("node:path");
const { WASI } = require("node:wasi");

const binary = process.argv[2];
if (!binary || process.argv.length !== 3) {
    throw new Error("Usage: node verify-wasi-sdk.cjs <platform_sdk_consumer>");
}

const moduleBytes = new WebAssembly.Module(readFileSync(binary));
const fixture = mkdtempSync(join(tmpdir(), "nxr-wasi-sdk-"));
const guestDirectory = "/nxr-wasi-test";

// A WASI instance can be started once, so each case gets a separate host configuration.
function run(args, preopens, directoryEnv = {}) {
    const wasi = new WASI({
        version: "preview1",
        args: [binary, ...args],
        env: { TMPDIR: guestDirectory, HOME: guestDirectory, ...directoryEnv },
        preopens,
        returnOnExit: true,
    });
    const instance = new WebAssembly.Instance(moduleBytes, wasi.getImportObject());
    const status = wasi.start(instance);
    if (status !== 0) {
        throw new Error(`SDK consumer ${args[0] ?? "smoke"} failed with exit status ${status}`);
    }
}

try {
    const granted = { [guestDirectory]: fixture };
    run([], granted);
    const appDirectories = {};
    for (const [variable, directory] of Object.entries({
        XDG_DATA_HOME: "data",
        XDG_CONFIG_HOME: "config",
        XDG_CACHE_HOME: "cache",
        XDG_STATE_HOME: "state",
    })) {
        mkdirSync(join(fixture, directory));
        appDirectories[variable] = `${guestDirectory}/${directory}`;
    }
    run(["granted"], granted, appDirectories);
    const written = readFileSync(join(fixture, "platform-sdk-test.txt"), "utf8");
    if (written !== "WASI temporary directory\n") {
        throw new Error("SDK consumer did not write to the mapped temporary directory");
    }
    run(["home-fallback"], granted);
    run(["relative-base"], granted, { XDG_DATA_HOME: "relative" });
    run(["unmapped"], {}, { XDG_DATA_HOME: guestDirectory });
    console.log("WASI SDK directory checks passed");
} finally {
    rmSync(fixture, { recursive: true, force: true });
}
