//! Replay Strata's exact 4 KiB schedule against the upstream in-process overlay.
//! Only foreground data operations have comparable semantics in this fixture.
#[path = "LAYERFS_SUPPORT/fixture.rs"]
mod common;
#[path = "LAYERFS_SUPPORT/harness.rs"]
mod harness;
mod workspace;

use harness::*;
use std::time::Instant;

const GROUP: usize = 1000;
const LENGTH: usize = 4096;

/// Match fanout.cc's 16 native words repeated to form one complete file.
fn image(id: usize, revision: usize) -> [u8; LENGTH] {
    let mut value = ((revision as u64) << 32) | (id + 1) as u64;
    let mut bytes = [0; LENGTH];
    for word in bytes[..128].chunks_exact_mut(8) {
        word.copy_from_slice(&value.to_ne_bytes());
        value ^= value << 13;
        value ^= value >> 7;
        value ^= value << 17;
    }
    let mut size = 128;
    while size < LENGTH {
        bytes.copy_within(..size, size);
        size *= 2;
    }
    bytes
}

/// Time checked calls with the same ordinal and per-operation timer as Strata.
fn measure(label: &str, count: usize, mut action: impl FnMut(usize)) {
    let mut latency = vec![0.0; count];
    let begin = Instant::now();
    for (i, time) in latency.iter_mut().enumerate() {
        let start = Instant::now();
        action(i);
        *time = start.elapsed().as_secs_f64() * 1e6;
    }
    let elapsed = begin.elapsed().as_secs_f64();
    latency.sort_by(f64::total_cmp);
    println!(
        "{label},{count},{:.3},{:.3},{:.3},{:.3}",
        count as f64 / elapsed,
        latency[count / 2],
        latency[count * 99 / 100],
        latency[count - 1]
    );
}

/// Create a fresh overlay, consume the shared trace and verify every live file.
fn main() {
    let schedule = std::fs::read_to_string(std::env::args_os().nth(1).unwrap()).unwrap();
    let mut stream = schedule.split_ascii_whitespace().map(|s| s.parse::<usize>().unwrap());
    let files = stream.next().unwrap();
    let count = stream.next().unwrap();
    assert!((1..=1_000_000).contains(&files) && (1..=10_000_000).contains(&count));
    let ids: Vec<_> = stream.by_ref().take(files).collect();
    let mut seen = vec![false; files];
    for &id in &ids {
        assert!(!std::mem::replace(&mut seen[id], true));
    }
    assert_eq!(ids.len(), files);
    let mut requests = Vec::with_capacity(count);
    let mut peers = Vec::with_capacity(count);
    for _ in 0..count {
        let request = stream.next().unwrap();
        let peer = stream.next().unwrap();
        assert!(request < files && peer < files);
        requests.push(request);
        peers.push(peer);
    }
    assert!(stream.next().is_none());

    let bench = workspace::open("fanout");
    let mut folders = Vec::new();
    let mut serials = Vec::with_capacity(files);
    let start = Instant::now();
    for id in 0..files {
        if id % GROUP == 0 {
            let dir = format!("d{:05}", id / GROUP);
            folders.push(bench.applied(mkdir(1, &dir), T1).unwrap().serial);
        }
        let name = format!("f{:03}", id % GROUP);
        let serial = bench.applied(create(folders[id / GROUP], &name), T1).unwrap().serial;
        bench.applied(write(serial, 0, &image(id, 0)), T1);
        serials.push(serial);
        if (id + 1) % 100000 == 0 {
            eprintln!("seed {} {:.3}", id + 1, start.elapsed().as_secs_f64());
        }
    }
    let handles: Vec<_> = ids.iter().map(|&id| serials[id]).collect();
    let mut edits = vec![0; files];
    let mut output = Vec::with_capacity(LENGTH);
    let mut read = |index: usize, revision: usize| {
        output.clear();
        let n = bench
            .window(|view| view.read(&bench.overlay, handles[index], 0, LENGTH as u32, &mut output))
            .unwrap();
        assert_eq!(n as usize, LENGTH);
        assert!(output == image(ids[index], revision));
    };
    let put = |index: usize, revision: usize| {
        bench.applied(write(handles[index], 0, &image(ids[index], revision)), T2);
    };

    println!("phase,ops,front_s,p50_us,p99_us,max_us");
    measure("first-read", files, |i| read(i, 0));
    measure("random-read", count, |i| read(requests[i], 0));
    // Touch the same files as the alias phase. Lookup has no private POSIX
    // cursor or close and is deliberately excluded from the comparison.
    for &index in &peers {
        let id = ids[index];
        let serial = bench.lookup(folders[id / GROUP], &format!("f{:03}", id % GROUP)).unwrap().serial;
        assert_eq!(serial, handles[index]);
        read(index, 0);
    }
    measure("random-write", count, |i| {
        put(requests[i], i + 1);
        edits[requests[i]] = i + 1;
    });
    measure("mixed", count, |i| {
        put(peers[i], count + i + 1);
        edits[peers[i]] = count + i + 1;
        read(requests[i], edits[requests[i]]);
    });
    for (index, &revision) in edits.iter().enumerate() {
        read(index, revision);
    }
    eprintln!("verified {files} live files, {} bytes", files * LENGTH);
}
