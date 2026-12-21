//! Measure native analytic queries while keeping input decoding out of the timer.
use solidcore_ops::{curve, sweep};
use solidcore_record::{brep::{Curve, Frame}, Plane, Seg2, Vec2};
use std::io::{self, BufRead, Write};
use std::time::Instant;

pub fn trial() {
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut input = line.split_whitespace();
        let id = input.next().unwrap();
        let kind = input.next().unwrap().parse::<usize>().unwrap();
        let mut read = || input.next().unwrap().parse::<f64>().unwrap();
        let mut ellipse = || {
            let origin = std::array::from_fn(|_| read());
            let x_axis = std::array::from_fn(|_| read());
            let y_axis = std::array::from_fn(|_| read());
            let radii = [read(), read()];
            (Frame { origin, x_axis, y_axis }, radii)
        };
        let (frame, radii) = ellipse();
        let (other, axes) = ellipse();
        let normal = std::array::from_fn(|_| read());
        let range = [read(), read()];
        let angle = read();
        let count = read() as usize;
        let p: Vec<_> = (0..count).map(|_| Vec2::new(read(), read())).collect();
        let mut row = Vec::new();
        let ns;
        let polls = std::cell::Cell::new(0usize);
        if kind < 5 {
            use curve::EllipseTarget::*;
            let source = Curve::Ellipse { frame, radii };
            let point = other.origin;
            let target = match kind {
                0 => Point { point },
                1 => Segment { start: point, end: other.x_axis },
                2 => Plane { point, normal },
                3 => Arc { center: point, normal, start: other.x_axis, radius: axes[0], angle },
                _ => Ellipse { curve: Curve::Ellipse { frame: other, radii: axes } },
            };
            let cancel = || {
                polls.set(polls.get()+1);
                false
            };
            let start = Instant::now();
            let result = curve::ellipse_closest(&source, range, &target, &cancel);
            ns = start.elapsed().as_nanos();
            if let Ok(r) = result {
                row.extend([r.parameter, r.distance, r.gap, u8::from(r.certified) as f64]);
                row.extend(r.on_ellipse);
                row.extend(r.on_target);
            }
        } else {
            let plane = Plane { origin: frame.origin.into(), x: frame.x_axis.into(), y: frame.y_axis.into() };
            let segment = match kind {
                5 => Seg2::Line { a: p[0], b: p[1] },
                6 => Seg2::Arc { center: p[0], radius: axes[0], start: range[0], sweep: angle },
                7 => Seg2::Cubic { p0: p[0], p1: p[1], p2: p[2], p3: p[3] },
                8 => Seg2::Conic { a: p[0], apex: p[1], b: p[2], w: axes[0] },
                _ => Seg2::Bezier {
                    n: (count - 1) as u8,
                    p: std::array::from_fn(|i| p.get(i).copied().unwrap_or_default()),
                },
            };
            let start = Instant::now();
            let result = sweep::Curve::from_seg2(&segment, &plane);
            ns = start.elapsed().as_nanos();
            match result {
                Some(sweep::Curve::Line { start, end }) => {
                    row.push(0.);
                    row.extend(start);
                    row.extend(end);
                }
                Some(sweep::Curve::Arc { center, axis, reference, radius, start, end }) => {
                    row.push(1.);
                    row.extend(center);
                    row.extend(axis);
                    row.extend(reference);
                    row.extend([radius, start, end]);
                }
                Some(sweep::Curve::Nurbs { degree, points, knots }) => {
                    row.extend([2., degree as f64]);
                    row.extend(knots);
                    row.extend(points.into_iter().flatten());
                }
                None => {}
            }
        }
        write!(out, "{id} {ns} {}", polls.get()).unwrap();
        for v in row {
            write!(out, " {v}").unwrap();
        }
        writeln!(out).unwrap();
    }
}
