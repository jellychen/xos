#!/usr/bin/env python3
"""Compile and compare the pinned SolidCraft serial and native drawing worker adapters."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile


REVISION = "2e34587e1c246dbce92b509ae07a7022344798c8"
DRIVER = """
use std::sync::atomic::{AtomicUsize, Ordering::SeqCst};

fn main() {
    std::panic::set_hook(Box::new(|_| {}));
    let owner = std::thread::current().id();
    let runner: &dyn Workers = if std::env::args().nth(1).unwrap() == "serial" {
        &Serial
    } else {
        &Threads
    };
    for count in 2..=64 {
        for mode in 0..3 {
            let called = AtomicUsize::new(0);
            let done = AtomicUsize::new(0);
            let invalid = AtomicUsize::new(0);
            let started = runner.run(count, &|| {
                let slot = called.fetch_add(1, SeqCst);
                if std::thread::current().id() == owner {
                    invalid.fetch_add(1, SeqCst);
                }
                if mode == 2 || (mode == 1 && slot == 0) {
                    panic!("test worker failure");
                }
                done.fetch_add(1, SeqCst);
            });
            assert_eq!(invalid.load(SeqCst), 0);
            println!("{} {} {} {} {}", count, mode, started as u8, called.load(SeqCst), done.load(SeqCst));
        }
    }
}
"""


def source(root, crate, item):
    """Use the actual upstream definitions, excluding the unrelated drawing engine."""
    path = f"crates/{crate}/src/hlr.rs"
    text = subprocess.check_output(["git", "-C", root, "show", f"{REVISION}:{path}"], text=True)
    match = re.search("^" + item + r".*?^}", text, re.M | re.S)
    if not match:
        raise ValueError(f"missing {item} in {path}")
    return match.group()


def main():
    """Compare launch disposition and joined counters, excluding thread scheduling order."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("solidcraft", type=Path)
    parser.add_argument("serial", type=Path)
    parser.add_argument("parallel", type=Path)
    args = parser.parse_args()
    units = [source(args.solidcraft, "kernel-api", "pub trait Workers: Sync"),
             source(args.solidcraft, "kernel-api", "pub struct Serial;"),
             source(args.solidcraft, "kernel-solidcore", "pub struct Threads;")]
    with tempfile.TemporaryDirectory() as temp:
        oracle = Path(temp) / "reference"
        subprocess.run(["rustc", "--edition=2021", "-O", "-", "-o", oracle],
                       input="\n".join([*units, DRIVER]), text=True, check=True)
        for mode in ("serial", "parallel"):
            expected = subprocess.check_output([oracle, mode]).splitlines()
            actual = subprocess.check_output([getattr(args, mode).resolve(), "--drawing"]).splitlines()
            if len(actual) != 189 or actual != expected:
                raise RuntimeError(f"{mode} dispatch mismatch, expected {len(expected)} rows, got {len(actual)}")
            print(mode, len(actual), "identical worker records")


if __name__ == "__main__":
    main()
