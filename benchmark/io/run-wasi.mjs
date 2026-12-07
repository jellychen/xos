import { mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { WASI } from 'node:wasi';

if (process.argv.length !== 3) {
    console.error('Run node benchmark/io/run-wasi.mjs <io-tests.wasm>');
    process.exit(2);
}

const temporaryDirectory = mkdtempSync(join(tmpdir(), 'nxr-io-wasi-'));
try {
    const program = await WebAssembly.compile(readFileSync(process.argv[2]));
    for (const name of ['io', 'buffered', 'nonblocking', 'text', 'files']) {
        const wasi = new WASI({
            version: 'preview1',
            args: ['io-tests', name],
            env: { TMPDIR: '/tmp' },
            preopens: { '/tmp': temporaryDirectory },
            returnOnExit: true,
        });
        const instance = await WebAssembly.instantiate(program, wasi.getImportObject());
        const status = wasi.start(instance);
        if (status !== 0) {
            throw new Error(`${name} exited with status ${status}`);
        }
        console.log(`WASI ${name} passed`);
    }
} finally {
    rmSync(temporaryDirectory, { recursive: true, force: true });
}
