//! Runs extracted SolidCraft STEP store and check methods without an application build.

#![allow(dead_code)]

extern crate self as solidcraft_kernel;
extern crate self as solidcraft_kernel_api;
extern crate self as solidcraft_smlib;

use std::path::{Path, PathBuf};

mod cache;
mod checks;
mod import;
mod stop;

use cache::{key, store};
use checks::ImportChecks;
use import::{ImportCheckRun, ImportStore};

type ImportIssue = usize;
type ImportHeals = ();

/// The isolated comparison uses a temporary sibling for the application's atomic write hook.
fn write_atomic(path: &Path, packed: &[u8], _: bool) -> std::io::Result<()> {
    let tmp = path.with_extension("tmp");
    std::fs::write(&tmp, packed)?;
    std::fs::rename(tmp, path)
}

/// Produces the same identity and source byte combinations as the C++ comparison.
fn keys() {
    for i in 0..10000usize {
        let id = match i % 4 {
            0 => String::new(),
            1 => "build/1".into(),
            2 => "产品\"\\\t\u{8}\n\r\u{c}".into(),
            _ => char::from((i / 4 % 32) as u8).to_string(),
        };
        let body = match i % 3 {
            0 => None,
            1 => Some(i / 3),
            _ => Some(usize::MAX),
        };
        let rigor = if i % 7 < 3 { "Fast" } else { "Certified" };
        println!("{}", key(&id, &"X".repeat(i % 1027), body, i % 5 < 2, rigor));
    }
}

/// Calls the actual ImportCheckRun implementation with the upstream test constructor.
fn trace() {
    let empty = ImportChecks::default();
    println!(
        "{} {} {}",
        ImportCheckRun::is_running(&empty) as u8,
        ImportCheckRun::issues(&empty).unwrap().len(),
        ImportCheckRun::wait(&empty).unwrap().len()
    );
    for i in 0..4096 {
        let (run, task) = ImportChecks::running_for_tests();
        let shared = run.clone();
        if i % 5 == 0 {
            shared.cancel();
        }
        print!(
            "{} {} {} ",
            (run == shared) as u8,
            ImportCheckRun::is_running(&run) as u8,
            ImportCheckRun::issues(&shared).is_none() as u8
        );
        task(vec![0; i % 7]);
        if i % 5 == 1 {
            run.cancel();
        }
        let findings = ImportCheckRun::issues(&shared).unwrap();
        let settled = ImportCheckRun::wait(&run);
        println!(
            "{} {} {} {} {}",
            ImportCheckRun::is_running(&run) as u8,
            shared.stopped() as u8,
            findings.len(),
            settled.as_ref().map_or(-1, |v| v.len() as i32),
            settled.is_some_and(|v| std::sync::Arc::ptr_eq(&v, &findings)) as u8
        );
    }
}

/// Emits matching binary payloads on both sides of the cache exchange.
fn payload(i: usize) -> Vec<u8> {
    let sizes = [0, 1, 2, 3, 65535, 65536, 131071, 1048576];
    let size = sizes.get(i).copied().unwrap_or_else(|| i * 601 % 4093);
    let mut state = i as u32 + 1;
    (0..size)
        .map(|j| {
            state = state.wrapping_mul(1664525).wrapping_add(1013904223);
            match i % 4 {
                0 => 0,
                1 => (j % 251) as u8,
                2 => (state >> 28) as u8,
                _ => (state >> 24) as u8,
            }
        })
        .collect()
}

/// Consumes the other backend's entire payload or publishes one native entry.
fn exchange(directory: PathBuf, write: bool) {
    let store = store(directory);
    assert_eq!(store.identity(), "step-test");
    for i in 0..128 {
        let k = if i == 0 {
            "A".repeat(64)
        } else {
            key(store.identity(), &format!("entry {i}"), None, false, "Certified")
        };
        let bytes = payload(i);
        if write {
            store.write(&k, &bytes);
        } else {
            assert!(store.read(&k).as_ref() == Some(&bytes), "bad entry {i}");
        }
    }
    let invalid = "g".repeat(64);
    store.write(&invalid, b"bad");
    assert!(store.read(&invalid).is_none());
    println!("{} 128", store.identity());
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    match args[1].as_str() {
        "keys" => keys(),
        "checks" => trace(),
        "write" | "read" => exchange(PathBuf::from(&args[2]), args[1] == "write"),
        _ => panic!("unknown command"),
    }
}
