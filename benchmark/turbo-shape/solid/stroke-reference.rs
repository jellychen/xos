//! Replay projected strokes through SolidCore's public outline operations.
use solidcore_ops::outline::{self, Piece::*};
use solidcore_record::Vec2;
use std::io::{self, BufRead, Write};
use std::str::SplitWhitespace;

fn num(it: &mut SplitWhitespace<'_>) -> f64 {
    it.next().unwrap().parse().unwrap()
}
fn point(it: &mut SplitWhitespace<'_>) -> Vec2 {
    Vec2::new(num(it), num(it))
}
fn array(it: &mut SplitWhitespace<'_>) -> Vec<f64> {
    (0..num(it) as usize).map(|_| num(it)).collect()
}
fn piece(it: &mut SplitWhitespace<'_>) -> outline::Piece {
    match num(it) as usize {
        0 => Point(point(it)),
        1 => Line(point(it), point(it)),
        2 => Circle(point(it), num(it)),
        3 => Arc {
            c: point(it),
            a: point(it),
            b: point(it),
        },
        4 => Conic {
            a: point(it),
            apex: point(it),
            b: point(it),
            rho: num(it),
        },
        5 => Ellipse {
            c: point(it),
            major: point(it),
            minor: num(it),
        },
        6 => Spline {
            control: num(it) != 0.,
            degree: num(it) as u8,
            periodic: num(it) != 0.,
            pts: (0..num(it) as usize).map(|_| point(it)).collect(),
            nurbs: (num(it) != 0.).then(|| (array(it), array(it))),
        },
        _ => panic!(),
    }
}
fn emit(out: &mut Vec<u64>, pieces: Vec<outline::Piece>) {
    out.push(pieces.len() as u64);
    for g in pieces {
        let p = |a: Vec2| [a.x.to_bits(), a.y.to_bits()];
        match g {
            Point(a) => {
                out.push(0);
                out.extend(p(a));
            }
            Line(a, b) => {
                out.push(1);
                out.extend(p(a));
                out.extend(p(b));
            }
            Circle(c, r) => {
                out.push(2);
                out.extend(p(c));
                out.push(r.to_bits());
            }
            Arc { c, a, b } => {
                out.push(3);
                out.extend(p(c));
                out.extend(p(a));
                out.extend(p(b));
            }
            Conic { a, apex, b, rho } => {
                out.push(4);
                out.extend(p(a));
                out.extend(p(apex));
                out.extend(p(b));
                out.push(rho.to_bits());
            }
            Ellipse { c, major, minor } => {
                out.push(5);
                out.extend(p(c));
                out.extend(p(major));
                out.push(minor.to_bits());
            }
            Spline {
                pts,
                control,
                degree,
                periodic,
                nurbs,
            } => {
                out.extend([
                    6,
                    control as u64,
                    degree as u64,
                    periodic as u64,
                    pts.len() as u64,
                ]);
                for a in pts {
                    out.extend(p(a));
                }
                out.push(nurbs.is_some() as u64);
                if let Some((k, w)) = nurbs {
                    for a in [k, w] {
                        out.push(a.len() as u64);
                        out.extend(a.iter().map(|x| x.to_bits()));
                    }
                }
            }
        }
    }
}
fn main() {
    let timed = std::env::args().nth(1).as_deref() == Some("--timing");
    let mut elapsed = std::time::Duration::ZERO;
    let mut stdout = io::BufWriter::new(io::stdout().lock());
    for row in io::stdin().lock().lines() {
        let row = row.unwrap();
        let mut it = row.split_whitespace();
        let tol = num(&mut it);
        let q = point(&mut it);
        let g: Vec<_> = (0..num(&mut it) as usize).map(|_| piece(&mut it)).collect();
        assert!(it.next().is_none());
        let begin = std::time::Instant::now();
        let mut out: Vec<_> = g.iter().map(|x| outline::near(x, q, tol) as u64).collect();
        let idx = outline::interior_line_indexes(&g, tol).unwrap_or_default();
        let stretch = outline::tidy_stretch(g.clone());
        let silhouette = outline::tidy_silhouette(g.clone());
        let joints = outline::meet_at_shared_ends(g.clone(), tol);
        let merged = outline::drop_coincident(g, tol);
        elapsed += begin.elapsed();
        out.push(idx.len() as u64);
        out.extend(idx.iter().map(|i| *i as u64));
        for shapes in [stretch, silhouette, joints, merged] {
            emit(&mut out, shapes);
        }
        for v in out {
            write!(stdout, "{v} ").unwrap();
        }
        writeln!(stdout).unwrap();
    }
    if timed {
        eprintln!("{}", elapsed.as_nanos());
    }
}
