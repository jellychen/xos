//! Match wal-perf.cc compare mode over one or eight prefilled files.
#[path = "LAYERFS_SUPPORT/fixture.rs"]
mod common;
#[path = "LAYERFS_SUPPORT/harness.rs"]
mod harness;
mod workspace;

use harness::*;
use std::time::Instant;

const LENGTH: usize = 8 << 20;
const BLOCK: usize = 4096;
const CHUNK: usize = 64 << 10;

/// Verify the entire final image, including overlapping writes and untouched regions.
fn run(trial: u32, files: usize, count: usize) {
    let bench = workspace::open(&format!("multi-{trial}-{files}-{count}"));
    let length = LENGTH / files;
    let mut state = 7613 + trial;
    let mut random = || {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        state
    };
    let mut image: Vec<u8> = (0..LENGTH).map(|_| random() as u8).collect();
    let input: Vec<u8> = (0..count * BLOCK).map(|_| random() as u8).collect();
    let positions: Vec<usize> = (0..count)
        .map(|_| (random() as usize % (length / BLOCK)) * BLOCK)
        .collect();

    let mut serials = Vec::with_capacity(files);
    for (index, data) in image.chunks_exact(length).enumerate() {
        let serial = bench.applied(create(1, &index.to_string()), T1).unwrap().serial;
        for (i, chunk) in data.chunks_exact(CHUNK).enumerate() {
            bench.applied(write(serial, (i * CHUNK) as u64, chunk), T1);
        }
        serials.push(serial);
    }

    let start = Instant::now();
    for (i, bytes) in input.chunks_exact(BLOCK).enumerate() {
        bench.applied(write(serials[i % files], positions[i] as u64, bytes), T2);
    }
    let elapsed = start.elapsed().as_secs_f64();
    for (i, bytes) in input.chunks_exact(BLOCK).enumerate() {
        let pos = i % files * length + positions[i];
        image[pos..pos + BLOCK].copy_from_slice(bytes);
    }
    for (serial, expected) in serials.into_iter().zip(image.chunks_exact(length)) {
        assert!(bench.content(serial) == expected);
    }
    println!("multi-{files}-{count} {:.3}", count as f64 / elapsed);
}

fn main() {
    for trial in 1..=3 {
        for files in [1, 8] {
            for count in [128, 8192] {
                run(trial, files, count);
            }
        }
    }
}
