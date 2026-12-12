"use strict";

let compiler;

function compileStage({ source, stage }, slot) {
    const bytes = new TextEncoder().encode(source);
    const address = compiler._malloc(bytes.length + 1);
    if (!address) throw new Error("Could not allocate shader input.");
    try {
        compiler.HEAPU8.set(bytes, address);
        compiler.HEAPU8[address + bytes.length] = 0;
        const ok = compiler._asi_compile(address, bytes.length, stage, slot);
        return {
            stage,
            ast: ok ? JSON.parse(compiler.UTF8ToString(compiler._asi_ast())) : null,
            diagnostics: compiler.UTF8ToString(compiler._asi_diagnostics()),
            semanticError: compiler.UTF8ToString(compiler._asi_semantic_error())
        };
    } finally {
        compiler._free(address);
    }
}

self.onmessage = async ({ data }) => {
    const { id, shaders, binary } = data;
    try {
        if (binary) {
            compiler = await createAstiCompiler({ wasmBinary: new Uint8Array(binary) });
            self.postMessage({ ready: true });
            return;
        }
        if (!compiler) throw new Error("The compiler is still starting.");
        const results = shaders.map(compileStage);
        const linkError = results.every(result => result.ast && !result.semanticError)
            ? compiler.UTF8ToString(compiler._asi_check_link(results.length)) : null;
        self.postMessage({ id, results, linkError });
    } catch (error) {
        self.postMessage({ id, error: error.message || String(error) });
    }
};
