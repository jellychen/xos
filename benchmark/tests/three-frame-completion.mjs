/**
 * @file three-frame-completion.mjs
 * @brief Time complete WebGL2 frames without reading their pixels.
 */

/**
 * @brief Measure animation and rendering through the signaled GPU completion fence.
 * @param {WebGL2RenderingContext} gl Context used by render.
 * @param {(frame: number) => void} render Update and draw the specified frame.
 * @param {number} warmup Number of completed frames to discard before sampling.
 * @param {number} samples Number of tightly ordered completed frames to measure.
 * @return {Promise<{frameP50: number, frameP95: number}>} Nearest-rank durations in ms.
 */
export async function ProfileCompletedFrames(gl, render, warmup, samples) {
    // The browser can expose GPU completion only from a later task. MessageChannel
    // lets that task observe the fence without imposing the setTimeout clamp.
    const tasks = new MessageChannel();
    const complete = async index => {
        const start = performance.now();
        render(index);
        const fence = gl.fenceSync(gl.SYNC_GPU_COMMANDS_COMPLETE, 0);
        if (!fence) throw new Error("WebGL2 could not create a frame completion fence");
        try {
            gl.flush();
            return await new Promise((resolve, reject) => {
                tasks.port1.onmessage = () => {
                    const status = gl.clientWaitSync(fence, 0, 0);
                    const now = performance.now();
                    if (status === gl.ALREADY_SIGNALED || status === gl.CONDITION_SATISFIED) {
                        resolve(now - start);
                    } else if (status === gl.WAIT_FAILED || now - start >= 5000) {
                        reject(new Error("WebGL2 did not signal frame completion"));
                    } else {
                        tasks.port2.postMessage(null);
                    }
                };
                tasks.port2.postMessage(null);
            });
        } finally {
            tasks.port1.onmessage = null;
            gl.deleteSync(fence);
        }
    };
    try {
        for (let index = 0; index < warmup; ++index) await complete(index);
        const completion = [];
        for (let index = 0; index < samples; ++index) completion.push(await complete(index));
        if (gl.isContextLost() || gl.getError() !== gl.NO_ERROR) {
            throw new Error("WebGL2 could not complete the benchmark frames");
        }
        completion.sort((a, b) => a - b);
        return {
            frameP50: completion[Math.ceil(samples * 0.50) - 1],
            frameP95: completion[Math.ceil(samples * 0.95) - 1],
        };
    } finally {
        tasks.port1.close();
        tasks.port2.close();
    }
}
