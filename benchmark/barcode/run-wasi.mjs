import { readFile } from 'node:fs/promises';
import { WASI } from 'node:wasi';

// The C++ runtime expects argv[0] even when no benchmark arguments are supplied.
const wasi = new WASI({ version: 'preview1', args: process.argv.slice(2), returnOnExit: true });
const program = await WebAssembly.compile(await readFile(process.argv[2]));
const instance = await WebAssembly.instantiate(program, wasi.getImportObject());
process.exitCode = wasi.start(instance);
