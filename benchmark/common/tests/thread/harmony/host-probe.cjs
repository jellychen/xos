const { strict: assert } = require('node:assert');
const { once } = require('node:events');
const { resolve } = require('node:path');
const { Worker } = require('node:worker_threads');

async function main() {
    const modulePath = resolve(process.argv[2]);
    const probe = require(modulePath);
    const watchdog = setTimeout(() => process.abort(), 8000);
    for (let cycle = 0; cycle < 20; ++cycle) {
        assert.equal(await probe.start(), true);
        probe.stop();
    }

    // Exercise environment cleanup while work is still queued.
    for (let cycle = 0; cycle < 10; ++cycle) {
        const worker = new Worker(`
            const { parentPort, workerData } = require('node:worker_threads');
            require(workerData).start();
            parentPort.postMessage('ready');
            setInterval(() => {}, 1000);
        `, { eval: true, workerData: modulePath });
        await once(worker, 'message');
        await worker.terminate();
    }
    clearTimeout(watchdog);
    console.log('HARMONY_NODE_API_CONTRACT_PASSED');
}

main().catch((error) => {
    console.error(error);
    process.exit(1);
});
