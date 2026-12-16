//! Same work and seed as perf.cc, using the upstream in-process Workspace harness.
//! The standalone runner resolves these paths in the user's LayerFS checkout.
#[path = "LAYERFS_SUPPORT/fixture.rs"]
mod common;
#[path = "LAYERFS_SUPPORT/harness.rs"]
mod harness;
mod workspace;

use harness::*;
use std::time::Instant;

const COUNT: usize = 128;
const CHUNK: usize = 65536;
const RANDOM: usize = 4096;
const PASSES: usize = 32;

fn rate(name: &str, units: usize, work: impl FnOnce()) {
    let start = Instant::now();
    work();
    println!("{name} {:.3}", units as f64 / start.elapsed().as_secs_f64());
}

fn run(pass: usize) {
    let b = workspace::open(&format!("strata-{pass}"));
    let folder = b.applied(mkdir(1, "files"), T1).unwrap().serial;
    let names: Vec<_> = (0..COUNT).map(|i| format!("asset-{i}")).collect();
    let moves: Vec<_> = (0..COUNT).map(|i| format!("moved-{i}")).collect();

    rate("create", COUNT, || {
        for name in &names {
            b.applied(create(folder, name), T1);
        }
    });
    rate("stat", COUNT * PASSES, || {
        for _ in 0..PASSES {
            for name in &names {
                assert!(b.lookup(folder, name).is_some());
            }
        }
    });
    rate("readdir-128", COUNT, || {
        for _ in 0..COUNT {
            assert_eq!(b.list(folder).0.len(), COUNT);
        }
    });
    rate("rename", COUNT, || {
        for i in 0..COUNT {
            b.applied(rename((folder, &names[i]), (folder, &moves[i]), false, None), T1);
        }
    });
    rate("unlink", COUNT, || {
        for name in &moves {
            b.applied(unlink(folder, name), T1);
        }
    });
    assert!(b.list(folder).0.is_empty());

    let serial = b.applied(create(1, "sample-8m"), T1).unwrap().serial;
    let mut state = 126u32;
    let mut random = || {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        state
    };
    let bytes: Vec<u8> = (0..COUNT * CHUNK).map(|_| random() as u8).collect();
    let offsets: Vec<_> = (0..COUNT)
        .map(|_| (random() as usize % (bytes.len() / RANDOM)) * RANDOM)
        .collect();
    let mut out = Vec::with_capacity(CHUNK);
    let mut expected = bytes.clone();

    for scatter in [false, true] {
        let size = if scatter { RANDOM } else { CHUNK };
        let at = |i: usize| if scatter { offsets[i] } else { i * CHUNK };
        let units = if scatter { COUNT } else { 8 };
        let label = if scatter { "rand-W" } else { "seq-W" };
        let data: Vec<_> = bytes.chunks_exact(size).take(COUNT).collect();
        rate(label, units, || {
            for (i, chunk) in data.iter().enumerate() {
                b.applied(write(serial, at(i) as u64, chunk), T1);
            }
        });
        for (i, chunk) in data.iter().enumerate() {
            expected[at(i)..at(i) + size].copy_from_slice(chunk);
        }
        let label = if scatter { "rand-R" } else { "seq-R" };
        rate(label, units * PASSES, || {
            for i in 0..(COUNT * PASSES) {
                out.clear();
                let n = b.window(|view| {
                    view.read(&b.overlay, serial, at(i % COUNT) as u64, size as u32, &mut out)
                }).unwrap();
                assert_eq!(n as usize, size);
                std::hint::black_box(&out);
            }
        });
        assert_eq!(b.content(serial), expected);
    }

    rate("modify-1B", COUNT, || {
        for (i, byte) in expected.iter().enumerate().take(COUNT) {
            b.applied(write(serial, i as u64, &[!byte]), T2);
        }
    });
    rate("append-4K", COUNT, || {
        for chunk in bytes.chunks_exact(RANDOM).take(COUNT) {
            b.applied(append(serial, chunk), T2);
        }
    });
    rate("truncate", COUNT, || {
        for i in 0..COUNT {
            b.applied(resize(serial, (bytes.len() + RANDOM * (COUNT - i - 1)) as u64), T2);
        }
    });
    for byte in &mut expected[..COUNT] {
        *byte = !*byte;
    }
    assert_eq!(b.content(serial), expected);
    rate("clear", 1, || {
        b.applied(resize(serial, 0), T2);
    });
    assert!(b.content(serial).is_empty());
}

// Sustained overwrites of one 8 MiB file. Match edit.cc including data order.
fn edit(pass: usize, count: usize) {
    let b = workspace::open(&format!("edit-{count}-{pass}"));
    let serial = b.applied(create(1, "edit"), T1).unwrap().serial;
    let mut state = 126u32;
    let mut random = || {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        state
    };
    let mut expected: Vec<u8> = (0..COUNT * CHUNK).map(|_| random() as u8).collect();
    for (i, chunk) in expected.chunks_exact(CHUNK).enumerate() {
        b.applied(write(serial, (i * CHUNK) as u64, chunk), T1);
    }
    for size in [RANDOM, 1] {
        let offsets: Vec<_> = (0..count)
            .map(|_| (random() as usize % (expected.len() / size)) * size)
            .collect();
        let input: Vec<u8> = (0..count * size).map(|_| random() as u8).collect();
        rate(&format!("edit-{count}-{size}"), count, || {
            for (i, chunk) in input.chunks_exact(size).enumerate() {
                b.applied(write(serial, offsets[i] as u64, chunk), T2);
            }
        });
        for (i, chunk) in input.chunks_exact(size).enumerate() {
            expected[offsets[i]..offsets[i] + size].copy_from_slice(chunk);
        }
        assert_eq!(b.content(serial), expected);
    }
}

// Exercise independent file lengths. Neither setup nor verification enters the timer.
fn resize_cases(pass: usize) {
    let b = workspace::open(&format!("resize-{pass}"));
    let mut state = 126u32;
    let bytes: Vec<u8> = (0..COUNT * CHUNK)
        .map(|_| {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            state as u8
        })
        .collect();
    for (name, size, steps) in [
        ("shrink-4k", bytes.len() - RANDOM, 1),
        ("shrink-half", bytes.len() / 2, 1),
        ("shrink-unaligned", bytes.len() / 2 + 123, 1),
        ("shrink-128", bytes.len() - COUNT * RANDOM, COUNT),
        ("zero", 0, 1),
    ] {
        let serial = b.applied(create(1, name), T1).unwrap().serial;
        for (i, chunk) in bytes.chunks_exact(CHUNK).enumerate() {
            b.applied(write(serial, (i * CHUNK) as u64, chunk), T1);
        }
        rate(name, steps, || {
            for i in (0..steps).rev() {
                b.applied(resize(serial, (size + i * RANDOM) as u64), T2);
            }
        });
        assert_eq!(b.content(serial), &bytes[..size]);
        b.applied(resize(serial, bytes.len() as u64), T2);
        let actual = b.content(serial);
        assert_eq!(actual.len(), bytes.len());
        assert_eq!(&actual[..size], &bytes[..size]);
        assert!(actual[size..].iter().all(|&value| value == 0));
    }
}

fn main() {
    for pass in 0..3 {
        run(pass);
        resize_cases(pass);
    }
    for pass in 0..3 {
        for count in [128, 8192] {
            edit(pass, count);
        }
    }
}
