//! Time the reference fit after emitting all coefficients for independent comparison.

use solidcore_ops::fit_projection::fit_beziers;
use solidcore_record::Vec2;
use std::io::{self, BufRead, Write};
use std::time::Instant;

fn main() {
    let rounds: usize = std::env::args().nth(1).unwrap().parse().unwrap();
    let mut inputs = Vec::new();
    for row in io::stdin().lock().lines() {
        let line = row.unwrap();
        let mut data = line.split_whitespace();
        let periodic = data.next().unwrap() == "1";
        let n: usize = data.next().unwrap().parse().unwrap();
        let p: Vec<Vec2> = (0..n).map(|_| Vec2 {
            x: data.next().unwrap().parse().unwrap(),
            y: data.next().unwrap().parse().unwrap(),
        }).collect();
        inputs.push((periodic, p));
    }
    let mut out = io::BufWriter::new(io::stdout().lock());
    for (closed, points) in &inputs {
        for p in fit_beziers(points, *closed).unwrap().into_iter().flatten() {
            write!(out, "{} {} ", p.x, p.y).unwrap();
        }
        writeln!(out).unwrap();
    }
    out.flush().unwrap();
    let mut sum = 0.;
    let start = Instant::now();
    for _ in 0..rounds {
        for (closed, points) in &inputs {
            for p in fit_beziers(points, *closed).unwrap().into_iter().flatten() {
                sum += p.x + p.y;
            }
        }
    }
    eprintln!("{} {}", start.elapsed().as_nanos(), sum);
}
