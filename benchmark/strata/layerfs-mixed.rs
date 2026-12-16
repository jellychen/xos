//! Alternate a checked read of the preceding file with each 4 KiB write, matching wal-perf.cc.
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
    let bench = workspace::open(&format!("mixed-{trial}-{files}-{count}"));
    let size = LENGTH.max(files * BLOCK);
    let length = size / files;
    let mut state = 7613 + trial;
    let mut random = || {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        state
    };
    let mut image: Vec<u8> = (0..size).map(|_| random() as u8).collect();
    let input: Vec<u8> = (0..count * BLOCK).map(|_| random() as u8).collect();
    let positions: Vec<usize> = (0..count)
        .map(|_| (random() as usize % (length / BLOCK)) * BLOCK)
        .collect();

    let mut serials = Vec::with_capacity(files);
    for (index, data) in image.chunks_exact(length).enumerate() {
        let serial = bench.applied(create(1, &index.to_string()), T1).unwrap().serial;
        for (i, chunk) in data.chunks(CHUNK).enumerate() {
            bench.applied(write(serial, (i * CHUNK) as u64, chunk), T1);
        }
        serials.push(serial);
    }

    // Prepare expected bytes before timing. One in three probes reads the latest
    // write, the other probes use independent positions in the preceding file.
    let mut probes = vec![0u8; count * BLOCK];
    let mut offsets = Vec::with_capacity(count);
    for (i, bytes) in input.chunks_exact(BLOCK).enumerate() {
        let pos = i % files * length + positions[i];
        image[pos..pos + BLOCK].copy_from_slice(bytes);
        let offset = if i % 3 == 1 {
            positions[i - 1]
        } else {
            (random() as usize % (length / BLOCK)) * BLOCK
        };
        offsets.push(offset);
        let source = (i + files - 1) % files * length + offset;
        probes[i * BLOCK..(i + 1) * BLOCK].copy_from_slice(&image[source..source + BLOCK]);
    }

    let mut output = Vec::with_capacity(BLOCK);
    let mut latency = vec![0.0; count];
    let start = Instant::now();
    for (i, bytes) in input.chunks_exact(BLOCK).enumerate() {
        let begin = Instant::now();
        bench.applied(write(serials[i % files], positions[i] as u64, bytes), T2);
        let other = serials[(i + files - 1) % files];
        output.clear();
        let n = bench
            .window(|view| view.read(&bench.overlay, other, offsets[i] as u64, BLOCK as u32, &mut output))
            .unwrap();
        assert_eq!(n as usize, BLOCK);
        assert!(output == probes[i * BLOCK..(i + 1) * BLOCK]);
        latency[i] = begin.elapsed().as_secs_f64() * 1e6;
    }
    let elapsed = start.elapsed().as_secs_f64();
    latency.sort_by(f64::total_cmp);
    println!("p50-{files}-{count} {:.3}", latency[(count - 1) / 2]);
    println!("p99-{files}-{count} {:.3}", latency[(99 * count + 99) / 100 - 1]);
    println!("max-{files}-{count} {:.3}", latency[count - 1]);
    for (serial, expected) in serials.into_iter().zip(image.chunks_exact(length)) {
        assert!(bench.content(serial) == expected);
    }
    println!("mixed-{files}-{count} {:.3}", count as f64 / elapsed);
}

fn main() {
    if std::env::args().nth(1).as_deref() == Some("wide") {
        for trial in 1..=3 {
            for files in [
                64, 65, 128, 256, 512, 1024, 2048, 2049, 4096, 4097, 8192, 16384, 16385, 32768,
                32769, 65536,
            ] {
                let count = match files {
                    0..=8192 => 8192,
                    8193..=32768 => 32768,
                    _ => 65536,
                };
                run(trial, files, count);
            }
        }
        return;
    }
    let long = std::env::var_os("STRATA_TEST_MIXED_LONG").is_some();
    let counts: &[usize] = if long { &[65536] } else { &[128, 8192] };
    for trial in 1..=3 {
        for files in [8, 64] {
            for &count in counts {
                run(trial, files, count);
            }
        }
    }
}
