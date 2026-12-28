// Compile with runtime-failures.py against SolidCraft's original operations session.
use solidcore_ops::{ErrorClass, FailureCode, cancel, session};
use std::fmt::Write;

type Result<T> = std::result::Result<T, KernelError>;
type Answer = std::result::Result<u32, String>;
type Error = String;

#[derive(Clone, Copy, PartialEq)]
enum Rigor {
    Certified,
    Fast,
}

struct Solidcore;

fn code(kind: u16) -> FailureCode {
    FailureCode {
        call: "blend",
        kind,
        operation: "blend::original",
        class: ErrorClass::Refusal,
    }
}

fn print_code(out: &mut String, record: Option<ErrorCode>) {
    match record {
        Some(c) => write!(out, "{},{},{},{}", c.call, c.kind, c.operation, c.class).unwrap(),
        None => out.push('-'),
    }
}

fn operate(mode: u32, value: u32) -> Answer {
    assert!(session::in_call());
    match mode {
        5 | 11 => Err("declined".to_owned()),
        6 | 13 => panic!("panic"),
        7 => {
            let e = Solidcore
                .guarded_refusable("inner", "Inner", || Ok::<_, String>(1))
                .unwrap_err();
            Err(e.to_string())
        }
        _ => Ok(value),
    }
}

fn session_step(out: &mut String, mode: u32, value: u32) {
    let action = || Solidcore.guarded_refusable("sum", "Sum", || operate(mode, value));
    let mut print = |result| match result {
        Err(error) => write!(out, "error {error}").unwrap(),
        Ok(Err(refusal)) => write!(out, "refusal {refusal}").unwrap(),
        Ok(Ok(answer)) => write!(out, "ok {answer}").unwrap(),
    };
    if mode < 8 {
        print(action());
    } else {
        let token =
            cancel::CancelToken::after_polls(if mode == 13 { 2 } else { u64::from(mode - 8) });
        print(cancel::within(&token, action));
        write!(out, " {}", token.polls().unwrap()).unwrap();
    }
}

fn adapter_step(out: &mut String, mode: u32, value: u32) {
    let mapped = KernelError::Invalid("mapped".into());
    let c = code((value % 256) as u16);
    match mode {
        14 => print_code(out, Solidcore.take_failure_code().map(failure::error_code)),
        15 => Solidcore.clear_failures(),
        16 => solidcraft_smlib::failure::failed(c, &"断面".into()),
        17 => solidcraft_smlib::failure::failed(c, &"".into()),
        18 => solidcraft_smlib::failure::failed(c, &"invalid input: mapped".into()),
        19 => {
            let _ = failure::with_code(mapped, Some(failure::error_code(code(134))));
        }
        20 => {
            let _ = failure::with_code(
                KernelError::Failed("mapped".into()),
                Some(failure::error_code(c)),
            );
        }
        21 => {
            let _ = failure::with_code(mapped, None);
        }
        22 | 23 => {
            let kind = if mode == 22 { c } else { code(134) };
            out.push(
                if Solidcore.corner_edges_not_computed(&failure::error_code(kind)) {
                    '1'
                } else {
                    '0'
                },
            );
        }
        _ => unreachable!(),
    }
}

fn main() {
    std::panic::set_hook(Box::new(|_| {}));
    let count: usize = std::env::args().nth(1).unwrap().parse().unwrap();
    let mut state = 274061u32;
    let mut out = String::new();
    for _ in 0..count {
        state = state.wrapping_mul(1664525).wrapping_add(1013904223);
        let mode = (state >> 16) % 24;
        write!(out, "{state} {mode} ").unwrap();
        match mode {
            0 | 1 => {
                let old = Solidcore.set_thread_rigor(if mode == 0 {
                    Rigor::Certified
                } else {
                    Rigor::Fast
                });
                out.push(if old == Rigor::Fast { '1' } else { '0' });
            }
            2 | 3 => {
                let answer = Solidcore.guarded("probe", || {
                    assert!(GUARDED.with(std::cell::Cell::get) > 0);
                    if mode == 3 {
                        panic!("boom");
                    }
                    state
                });
                match answer {
                    Ok(v) => write!(out, "{v}").unwrap(),
                    Err(e) => write!(out, "{e}").unwrap(),
                }
            }
            4..=13 => session_step(&mut out, mode, state),
            _ => adapter_step(&mut out, mode, state),
        }
        assert!(!session::in_call() && GUARDED.with(std::cell::Cell::get) == 0);
        out.push_str(if session::certifies() { " 0" } else { " 1" });
        for c in [
            Solidcore.last_failure(),
            Solidcore.failure_code_in("检查断面后"),
            Solidcore.failure_code_in("断"),
            Solidcore.failure_code_for(&KernelError::Invalid("mapped".into())),
            Solidcore.failure_code_for(&KernelError::Failed("mapped".into())),
        ] {
            out.push(' ');
            print_code(&mut out, c);
        }
        out.push('\n');
    }
    print!("{out}");
}
