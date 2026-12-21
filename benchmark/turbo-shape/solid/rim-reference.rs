//! Replay rational boundaries against the pinned SolidCore operations.
use solidcore_ops::rational_rim::{rational_rim_gap, rational_rim_to_native_gap, Curve, SplineError};
use std::io::{self, BufRead, Write};
use std::str::SplitWhitespace;

struct Piece {
    interval: [f64; 2],
    degree: usize,
    knots: Vec<f64>,
    poles: Vec<[f64; 4]>,
}

fn read(input: &mut SplitWhitespace<'_>, n: usize) -> Vec<Piece> {
    (0..n).map(|_| {
        let interval = std::array::from_fn(|_| input.next().unwrap().parse().unwrap());
        let degree = input.next().unwrap().parse().unwrap();
        let k = input.next().unwrap().parse::<usize>().unwrap();
        let p = input.next().unwrap().parse::<usize>().unwrap();
        let mut next = || input.next().unwrap().parse::<f64>().unwrap();
        let knots = (0..k).map(|_| next()).collect();
        let poles = (0..p).map(|_| std::array::from_fn(|_| next())).collect();
        Piece { interval, degree, knots, poles }
    }).collect()
}

fn views(pieces: &[Piece]) -> Vec<([f64; 2], Curve<'_>)> {
    pieces.iter().map(|p| {
        (p.interval, Curve { degree: p.degree, knots: &p.knots, ctrl: &p.poles })
    }).collect()
}

pub fn trial(timing: bool) {
    let mut output = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace();
        let id = input.next().unwrap();
        let native = input.next().unwrap() == "1";
        let mask = input.next().unwrap().parse::<usize>().unwrap();
        let reversed = [mask & 1 != 0, mask & 2 != 0];
        let tolerance = input.next().unwrap().parse::<f64>().unwrap();
        let budget = input.next().unwrap().parse::<usize>().unwrap();
        let n = input.next().unwrap().parse::<usize>().unwrap();
        let m = input.next().unwrap().parse::<usize>().unwrap();
        let left = read(&mut input, n);
        let right = read(&mut input, m);
        let a = views(&left);
        let b = views(&right);
        let mut work = 0;
        let mut result = None;
        let count = if timing { 8 } else { 1 };
        let start = std::time::Instant::now();
        for _ in 0..count {
            work = budget;
            result = Some(std::hint::black_box(if native {
                rational_rim_to_native_gap(&a, &b[0].1, reversed, tolerance, &mut work)
            } else {
                rational_rim_gap(&a, &b, reversed, tolerance, &mut work)
            }));
        }
        let elapsed = if timing { start.elapsed().as_nanos() } else { 0 };
        let (status, bits) = match result.unwrap() {
            Ok(Some(x)) => (0, x.to_bits()),
            Ok(None) => (1, 0),
            Err(SplineError::Invalid(_)) => (2, 0),
            Err(SplineError::TooLarge(_)) => (3, 0),
        };
        writeln!(output, "{id} {status} {bits} {work} {elapsed}").unwrap();
    }
}
