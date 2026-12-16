//! Four writers sharing the upstream Workspace. Match stress.cc in workspace mode.
#[path = "LAYERFS_SUPPORT/fixture.rs"]
mod common;
#[path = "LAYERFS_SUPPORT/harness.rs"]
mod harness;
mod workspace;

use harness::*;
use layerfs_vfs::Outcome;
use std::sync::{Barrier, Mutex};
use std::thread;
use std::time::Instant;

const LANES: usize = 4;
const STEPS: usize = 1024;
const GROUPS: usize = 32;
const BLOCK: usize = 4096;
const REGION: usize = STEPS * BLOCK;
const PAIRS: usize = LANES * STEPS * GROUPS;

/// Issue a write and a read under separate owner acquisitions. Only the upstream
/// Overlay needs exclusive access. Each lane owns a disjoint range of the file.
fn run(trial: usize) {
    let mut bench = workspace::open(&format!("pairs-{trial}"));
    let serial = bench.applied(create(1, "data"), T1).unwrap().serial;
    bench.applied(resize(serial, (REGION * LANES) as u64), T1);
    let mut expected = vec![0u8; REGION * LANES];
    assert!(bench.content(serial) == expected);
    let mut state = 6821u32;
    let mut random = || {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        state
    };
    let mut input: Vec<u8> = (0..REGION * LANES).map(|_| random() as u8).collect();
    let offsets: Vec<usize> = (0..PAIRS).map(|_| random() as usize % STEPS).collect();
    let mut latency = vec![0.0f64; PAIRS];
    let workspace = &bench.workspace;
    let allocator = &bench.allocator;
    let phases = Barrier::new(LANES + 1);
    let owner = Mutex::new(&mut bench.overlay);

    let seconds = thread::scope(|scope| {
        for (lane, ((data, model), times)) in input
            .chunks_exact_mut(REGION)
            .zip(expected.chunks_exact_mut(REGION))
            .zip(latency.chunks_exact_mut(STEPS * GROUPS))
            .enumerate()
        {
            let phases = &phases;
            let offsets = &offsets;
            let owner = &owner;
            scope.spawn(move || {
                let mut output = Vec::with_capacity(BLOCK);
                for group in 0..GROUPS {
                    phases.wait();
                    for (step, bytes) in data.chunks_exact_mut(BLOCK).enumerate() {
                        let index = (group * LANES + lane) * STEPS + step;
                        let pos = offsets[index] * BLOCK;
                        let address = (lane * REGION + pos) as u64;
                        bytes[..4].copy_from_slice(&(index as u32).to_le_bytes());
                        let id = 1_000_000 + 2 * index as u64;
                        let start = Instant::now();
                        let operation = write(serial, address, bytes);
                        {
                            let guard = owner.lock().unwrap();
                            let overlay = &**guard;
                            let source = overlay.acquire_base_source(id).unwrap();
                            let view = workspace.view_for_source(source).unwrap();
                            let result = workspace.mutate(overlay, allocator, &view, operation, T2);
                            overlay.release_base_source(source).unwrap();
                            match result.unwrap() {
                                Outcome::Applied { publication, .. } => {
                                    overlay.reply_attempted(publication).unwrap();
                                }
                                other => panic!("write refused: {other:?}"),
                            }
                        }
                        output.clear();
                        {
                            let guard = owner.lock().unwrap();
                            let overlay = &**guard;
                            let source = overlay.acquire_base_source(id + 1).unwrap();
                            let view = workspace.view_for_source(source).unwrap();
                            let n = view.read(overlay, serial, address, BLOCK as u32, &mut output);
                            overlay.release_base_source(source).unwrap();
                            assert_eq!(n.unwrap() as usize, BLOCK);
                        }
                        times[group * STEPS + step] = start.elapsed().as_secs_f64() * 1e6;
                        assert!(output == bytes);
                        model[pos..pos + BLOCK].copy_from_slice(bytes);
                    }
                    phases.wait();
                }
            });
        }
        let start = Instant::now();
        for _ in 0..GROUPS {
            phases.wait();
            phases.wait();
        }
        start.elapsed().as_secs_f64()
    });
    assert!(bench.content(serial) == expected);
    latency.sort_unstable_by(f64::total_cmp);
    println!(
        "stress layerfs {trial} {PAIRS} {seconds:.6} {:.1} {:.3} {:.3} {:.3} {:.3} {:.3} -",
        PAIRS as f64 / seconds,
        latency[PAIRS / 2 - 1],
        latency[PAIRS * 95 / 100],
        latency[PAIRS * 99 / 100],
        latency[PAIRS * 999 / 1000],
        latency[PAIRS - 1],
    );
}

fn main() {
    for trial in 1..=3 {
        run(trial);
    }
}
