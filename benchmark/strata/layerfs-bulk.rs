//! Same 256 MiB trace and in-timer byte verification as bulk.cc.
#[path = "LAYERFS_SUPPORT/fixture.rs"]
mod common;
#[path = "LAYERFS_SUPPORT/harness.rs"]
mod harness;
mod workspace;

use harness::*;
use std::time::Instant;

const LENGTH: usize = 256 << 20;
const CHUNK: usize = 64 << 10;
const BLOCK: usize = 4096;
const COUNT: usize = 8192;

fn measure(label: &str, units: usize, work: impl FnOnce()) {
    let begin = Instant::now();
    work();
    println!("{label} {:.3}", units as f64 / begin.elapsed().as_secs_f64());
}

fn run(trial: usize) {
    let bench = workspace::open(&format!("bulk-{trial}"));
    let serial = bench.applied(create(1, "data"), T1).unwrap().serial;
    let mut state = 126u32;
    let mut random = || {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        state
    };
    let mut image: Vec<u8> = (0..LENGTH).map(|_| random() as u8).collect();
    let positions: Vec<usize> = (0..COUNT)
        .map(|_| (random() as usize % (LENGTH / BLOCK)) * BLOCK)
        .collect();
    let changes: Vec<u8> = (0..COUNT * BLOCK).map(|_| random() as u8).collect();
    let mut output = Vec::with_capacity(CHUNK);
    let mut read = |data: &[u8], pos: usize, size: usize| {
        output.clear();
        let n = bench
            .window(|view| view.read(&bench.overlay, serial, pos as u64, size as u32, &mut output))
            .unwrap();
        assert_eq!(n as usize, size);
        assert!(output == data[pos..pos + size]);
    };

    measure("seq-W", LENGTH >> 20, || {
        for (i, bytes) in image.chunks_exact(CHUNK).enumerate() {
            bench.applied(write(serial, (i * CHUNK) as u64, bytes), T1);
        }
    });
    measure("seq-R", LENGTH >> 20, || {
        for pos in (0..LENGTH).step_by(CHUNK) {
            read(&image, pos, CHUNK);
        }
    });
    measure("rand-R", COUNT, || {
        for &pos in &positions {
            read(&image, pos, BLOCK);
        }
    });
    measure("rand-W", COUNT, || {
        for (&pos, bytes) in positions.iter().zip(changes.chunks_exact(BLOCK)) {
            bench.applied(write(serial, pos as u64, bytes), T2);
        }
    });
    for (&pos, bytes) in positions.iter().zip(changes.chunks_exact(BLOCK)) {
        image[pos..pos + BLOCK].copy_from_slice(bytes);
    }
    measure("rand-after", COUNT, || {
        for &pos in &positions {
            read(&image, pos, BLOCK);
        }
    });
    measure("scan-after", LENGTH >> 20, || {
        for pos in (0..LENGTH).step_by(CHUNK) {
            read(&image, pos, CHUNK);
        }
    });
}

fn main() {
    for trial in 1..=3 {
        run(trial);
    }
}
