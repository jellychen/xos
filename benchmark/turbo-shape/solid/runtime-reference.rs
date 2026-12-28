// Driver for the original SolidCore cancellation token, stop, cancel and watch modules.
// Build with runtime.py. The driver never implements the signal or scope machinery.

use cancel::CancelToken;
use std::fmt::Write;
use std::io::{self, Read};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Arc;

#[derive(Default)]
struct Observer(AtomicUsize);

impl watch::Watch for Observer {
    fn cancelled(&self) -> bool {
        self.0.load(Ordering::Relaxed) > 0
    }

    fn progress(&self, stage: &'static str, done: usize, total: usize) {
        assert_eq!(stage, "converting");
        self.0.store(done.min(total), Ordering::Relaxed);
    }
}

fn replay(out: &mut String, first: u64, fuel: u64, actions: u64) {
    let a = CancelToken::after_polls(first);
    let b = CancelToken::with_fuel(fuel);
    let c = CancelToken::new();
    let left = if actions & 1 == 0 {
        a.either(&b)
    } else {
        c.either(&a)
    };
    let right = if actions & 2 == 0 {
        b.either(&c)
    } else {
        a.either(&c)
    };
    cancel::within(&right, || {
        cancel::within(&left, || {
            let joined = cancel::current().unwrap();
            for i in 0..12 {
                match (actions >> (i * 4 + 2)) & 15 {
                    1 => a.cancel(),
                    2 => b.cancel(),
                    3 => c.cancel(),
                    4 => joined.cancel(),
                    5 => a.reset(),
                    6 => b.reset(),
                    7 => c.reset(),
                    8 => joined.reset(),
                    9 => {
                        let _ = b.is_cancelled();
                    }
                    10 => {
                        let _ = a.is_cancelled();
                    }
                    _ => {}
                }
                let stopped = cancel::is_cancelled();
                let (spent, limit) = joined.out_of_fuel().unwrap_or((0, 0));
                write!(
                    out,
                    "{} {} {} {} {} {} {} ",
                    stopped as u8,
                    joined.is_explicitly_cancelled() as u8,
                    joined.polls().unwrap_or(u64::MAX),
                    a.polls().unwrap(),
                    b.polls().unwrap(),
                    spent,
                    limit
                )
                .unwrap();
            }
        });
        write!(out, "{} ", cancel::is_cancelled() as u8).unwrap();
    });
    assert!(cancel::current().is_none());
    let outer = stop::Stop::new();
    let inner = if actions & 4 == 0 {
        stop::Stop::new()
    } else {
        outer.clone()
    };
    if actions & 8 != 0 {
        inner.stop();
    }
    let w = Arc::new(Observer::default());
    watch::watching(w.clone(), || {
        outer.within(|| {
            inner.within(|| {
                let token = stop::token().unwrap();
                write!(out, "{} ", token.is_cancelled() as u8).unwrap();
                match (actions >> 4) & 3 {
                    0 => outer.stop(),
                    1 => inner.stop(),
                    2 => token.cancel(),
                    _ => {}
                }
                let done = ((actions >> 6) & 15) as usize;
                watch::current()
                    .unwrap()
                    .progress("converting", done.min(8), 8);
                let muted = watch::scoped(None, watch::cancelled);
                write!(
                    out,
                    "{} {} {} {} {} {} ",
                    token.is_cancelled() as u8,
                    outer.is_stopped() as u8,
                    inner.is_stopped() as u8,
                    w.0.load(Ordering::Relaxed),
                    muted as u8,
                    watch::cancelled() as u8
                )
                .unwrap();
            });
            writeln!(out, "{}", stop::token().unwrap().is_cancelled() as u8).unwrap();
        });
    });
    assert!(stop::token().is_none() && watch::current().is_none());
}

fn main() {
    let mut input = String::new();
    io::stdin().read_to_string(&mut input).unwrap();
    let mut out = String::new();
    for line in input.lines() {
        let mut fields = line.split_whitespace().map(|s| s.parse::<u64>().unwrap());
        replay(
            &mut out,
            fields.next().unwrap(),
            fields.next().unwrap(),
            fields.next().unwrap(),
        );
        assert!(fields.next().is_none());
    }
    print!("{out}");
}
