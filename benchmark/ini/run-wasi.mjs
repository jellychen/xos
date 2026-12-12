import { mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { WASI } from 'node:wasi';

const program = await WebAssembly.compile(await readFile(process.argv[2]));

async function run(args, preopens) {
    const wasi = new WASI({ version: 'preview1', args, preopens, returnOnExit: true });
    const instance = await WebAssembly.instantiate(program, wasi.getImportObject());
    const status = wasi.start(instance);
    if (status !== 0) {
        throw new Error(`INI test returned ${status}`);
    }
}

await run(['ini_tests'], {});
const directory = await mkdtemp(join(tmpdir(), 'ini-wasi-'));
try {
    await writeFile(join(directory, 'fixture.ini'), 'key=file\n');
    await run(['ini_tests', '/data/fixture.ini'], { '/data': directory });
} finally {
    await rm(directory, { recursive: true, force: true });
}
