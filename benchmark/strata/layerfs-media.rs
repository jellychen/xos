//! Replay real media against the same upstream VFS workspace as layerfs-bulk.rs.
#[path = "LAYERFS_SUPPORT/fixture.rs"]
mod common;
#[path = "LAYERFS_SUPPORT/harness.rs"]
mod harness;
mod workspace;

use harness::*;
use std::path::PathBuf;
use std::time::Instant;

const CHUNK: usize = 65536;
const PAGE: usize = 4096;

/// Report time per file for streaming, per block for seeks, with no invented flush barrier.
fn measure(bench: &Bench, label: &str, count: usize, bytes: usize, mut action: impl FnMut(usize)) {
    let mut times = vec![0.0; count];
    // Read upstream cumulative diagnostics only outside the measured interval.
    let before = std::env::var_os("MEDIA_LAYER_PROFILE").map(|_| (
        bench.demand(), bench.cache.diagnostics().unwrap(), bench.overlay.payload_work(),
    ));
    let begin = Instant::now();
    for (i, latency) in times.iter_mut().enumerate() {
        let stamp = Instant::now();
        action(i);
        *latency = stamp.elapsed().as_secs_f64() * 1e6;
    }
    let elapsed = begin.elapsed().as_secs_f64();
    if let Some((demand, base, local)) = before {
        let current = bench.cache.diagnostics().unwrap();
        let work = bench.overlay.payload_work().since(local);
        eprintln!("{label},{},{},{},{},{},{},{},{},{},{}",
                  work.write_input_bytes, work.write_cells, work.partial_write_cells,
                  work.read_local_copy_bytes, bench.demand() - demand,
                  current.cache_hits - base.cache_hits, current.cache_misses - base.cache_misses,
                  current.authenticated_bytes - base.authenticated_bytes,
                  current.payload_batches - base.payload_batches,
                  current.payload_bytes - base.payload_bytes);
    }
    times.sort_by(f64::total_cmp);
    println!("{label},{count},{bytes},{elapsed:.9},,{:.3},{:.3},{:.3}",
             times[count / 2], times[count * 99 / 100], times[count - 1]);
}

/// Use actual media fragments as the patches, taking all donors before the first edit.
fn main() {
    let source = PathBuf::from(std::env::args().nth(1).unwrap());
    let text = std::fs::read_to_string(std::env::args().nth(2).unwrap()).unwrap();
    let mut trace = text.split_ascii_whitespace();
    let count = trace.next().unwrap().parse::<usize>().unwrap();
    let operations = trace.next().unwrap().parse::<usize>().unwrap();
    let names: Vec<_> = trace.by_ref().take(count).collect();
    assert_eq!(names.len(), count);
    let mut data: Vec<_> = names.iter().map(|name| {
        assert!(name.starts_with('m') && !name.contains('/'));
        std::fs::read(source.join(name)).unwrap()
    }).collect();
    let total: usize = data.iter().map(Vec::len).sum();
    let mut patches = Vec::with_capacity(PAGE * operations);
    let mut requests = Vec::with_capacity(operations);
    for _ in 0..operations {
        let mut num = || trace.next().unwrap().parse::<usize>().unwrap();
        let (id, offset, donor, start) = (num(), num(), num(), num());
        assert!(offset + PAGE <= data[id].len());
        patches.extend_from_slice(&data[donor][start..start + PAGE]);
        requests.push((id, offset));
    }
    assert!(trace.next().is_none());
    let bench = workspace::open("media");
    let mut handles = Vec::with_capacity(count);
    measure(&bench, "create", count, 0, |i| {
        handles.push(bench.applied(create(1, names[i]), T1).unwrap().serial);
    });
    measure(&bench, "seq-write", count, total, |i| {
        for (n, bytes) in data[i].chunks(CHUNK).enumerate() {
            bench.applied(write(handles[i], (n * CHUNK) as u64, bytes), T1);
        }
    });
    let mut output = Vec::with_capacity(CHUNK);
    let mut read = |id: usize, pos: usize, expected: &[u8]| {
        output.clear();
        let n = bench.window(|view| {
            view.read(&bench.overlay, handles[id], pos as u64, expected.len() as u32, &mut output)
        }).unwrap();
        assert_eq!(n as usize, expected.len());
        assert_eq!(output.len(), expected.len());
        assert!(output == expected);
    };
    let mut verify = |data: &[Vec<u8>], after: bool| {
        if !after {
            if std::env::var_os("MEDIA_REVISIT").is_some() {
                for label in ["random-first", "random-repeat"] {
                    measure(&bench, label, operations, operations * PAGE, |i| {
                        let (id, pos) = requests[i];
                        read(id, pos, &data[id][pos..pos + PAGE]);
                    });
                }
            }
            measure(&bench, "seq-read", count, total, |id| {
                for (n, bytes) in data[id].chunks(CHUNK).enumerate() {
                    read(id, n * CHUNK, bytes);
                }
            });
        }
        measure(&bench, if after { "random-after" } else { "random-read" },
                operations, operations * PAGE, |i| {
            let (id, pos) = requests[i];
            read(id, pos, &data[id][pos..pos + PAGE]);
        });
        if after {
            measure(&bench, "scan-after", count, total, |id| {
                for (n, bytes) in data[id].chunks(CHUNK).enumerate() {
                    read(id, n * CHUNK, bytes);
                }
            });
        }
    };
    verify(&data, false);
    measure(&bench, "random-write", operations, operations * PAGE, |i| {
        let (id, pos) = requests[i];
        bench.applied(write(handles[id], pos as u64, &patches[i * PAGE..(i + 1) * PAGE]), T2);
    });
    for (i, &(id, pos)) in requests.iter().enumerate() {
        data[id][pos..pos + PAGE].copy_from_slice(&patches[i * PAGE..(i + 1) * PAGE]);
    }
    verify(&data, true);
    println!("verified,{count},{total}");
}
