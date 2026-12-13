/**
 * @file three-block-texture.mjs
 * @brief Decode authored compressed texture levels for the offline replay writer.
 * @details The codec owns a separate context with no scene, cameras or renderer.
 * It can only sample a source mip at its original resolution. Render targets,
 * videos and canvas images are never valid inputs. No code runs in Nerion.
 */
export function InstallBlockDecoder() {
    let gl;
    let formats;
    let budget = 24 * 1024 * 1024;

    /**
     * @brief Use the browser's block decoders without changing the demo's state.
     */
    function Initialize() {
        gl = new OffscreenCanvas(1, 1).getContext("webgl2", { antialias: false, depth: false });
        if (!gl) return;
        for (const name of gl.getSupportedExtensions()) {
            if (name.includes("compressed_texture")) gl.getExtension(name);
        }
        formats = new Set(gl.getParameter(gl.COMPRESSED_TEXTURE_FORMATS));
        const program = gl.createProgram();
        /*
         * texelFetch avoids filtering, transfer functions and UV resampling.
         * The oversized triangle covers the entire mip without a diagonal.
         */
        for (const [stage, source] of [
            [gl.VERTEX_SHADER, `#version 300 es
                void main() {
                    vec2 corner = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
                    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
                }`],
            [gl.FRAGMENT_SHADER, `#version 300 es
                precision highp float;
                uniform highp sampler2D blocks;
                out vec4 texel;
                void main() {
                    texel = texelFetch(blocks, ivec2(gl_FragCoord.xy), 0);
                }`]
        ]) {
            const shader = gl.createShader(stage);
            gl.shaderSource(shader, source);
            gl.compileShader(shader);
            gl.attachShader(program, shader);
            gl.deleteShader(shader);
        }
        gl.linkProgram(program);
        if (!gl.getProgramParameter(program, gl.LINK_STATUS)) {
            formats.clear();
            return;
        }
        gl.useProgram(program);
        gl.disable(gl.DITHER);
    }

    /**
     * @brief Return a single decoded input layer, or null on unsupported data.
     */
    window.__nerionBlock = (texture, layer = 0) => {
        const mip = texture.mipmaps?.[0];
        if (!mip?.data || texture.isRenderTargetTexture || texture.isCubeTexture) return null;
        const { width, height, data } = mip;
        const depth = texture.image.depth ?? 1;
        const size = data.byteLength / depth;
        if (!(width > 0 && height > 0 && width <= 8192 && height <= 8192 && width * height <= budget &&
              Number.isInteger(size) && Number.isInteger(layer) && layer >= 0 && layer < depth)) return null;
        const bytes = new Uint8Array(data.buffer, data.byteOffset + layer * size, size);
        if (texture.format === 1023 && bytes.length === width * height * 4) return bytes;
        if (gl === undefined) Initialize();
        if (!formats?.has(texture.format) || gl.isContextLost()) return null;
        budget -= width * height;
        gl.canvas.width = width;
        gl.canvas.height = height;
        const input = gl.createTexture();
        try {
            gl.bindTexture(gl.TEXTURE_2D, input);
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
            gl.compressedTexImage2D(gl.TEXTURE_2D, 0, texture.format, width, height, 0, bytes);
            if (gl.getError() !== gl.NO_ERROR) return null;
            gl.viewport(0, 0, width, height);
            gl.drawArrays(gl.TRIANGLES, 0, 3);
            const rgba = new Uint8Array(width * height * 4);
            gl.readPixels(0, 0, width, height, gl.RGBA, gl.UNSIGNED_BYTE, rgba);
            return gl.getError() === gl.NO_ERROR ? rgba : null;
        } finally {
            gl.deleteTexture(input);
        }
    };
}
