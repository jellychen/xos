//! Run public SolidCore DXF operations on isolated paths in source order.
use solidcore_ops::dxf::export::{self as dxf, PathShape, PathStyle, ScalarEncoding};
use solidcore_record::{Seg2, Vec2};
use std::io::{self, BufRead, Write};
use std::str::SplitWhitespace;

fn number(row: &mut SplitWhitespace) -> f64 {
    row.next().unwrap().parse().unwrap()
}
fn point(row: &mut SplitWhitespace) -> Vec2 {
    Vec2 {
        x: number(row),
        y: number(row),
    }
}
fn piece(row: &mut SplitWhitespace) -> Seg2 {
    match row.next().unwrap() {
        "L" => Seg2::Line {
            a: point(row),
            b: point(row),
        },
        "A" => Seg2::Arc {
            center: point(row),
            radius: number(row),
            start: number(row),
            sweep: number(row),
        },
        "Q" => Seg2::Conic {
            a: point(row),
            apex: point(row),
            b: point(row),
            w: number(row),
        },
        "C" => Seg2::Cubic {
            p0: point(row),
            p1: point(row),
            p2: point(row),
            p3: point(row),
        },
        "B" => {
            let n = number(row) as u8;
            let mut p = [Vec2 { x: 0., y: 0. }; 10];
            for v in p.iter_mut().take(n as usize + 1) {
                *v = point(row);
            }
            Seg2::Bezier { n, p }
        }
        _ => panic!("invalid fixture"),
    }
}

fn shape(out: &mut impl Write, s: dxf::Shape) -> io::Result<()> {
    match s {
        PathShape::Line(a, b) => write!(out, " L {} {} {} {}", a.x, a.y, b.x, b.y),
        PathShape::Arc { c, r, a0, a1 } => write!(out, " A {} {} {} {} {}", c.x, c.y, r, a0, a1),
        PathShape::Circle { c, r } => write!(out, " O {} {} {}", c.x, c.y, r),
        PathShape::Ellipse {
            c,
            major,
            ratio,
            t0,
            t1,
        } => write!(
            out,
            " E {} {} {} {} {} {} {}",
            c.x, c.y, major.x, major.y, ratio, t0, t1
        ),
        PathShape::Spline {
            degree,
            knots,
            ctrl,
            weights,
        } => {
            write!(out, " S {} {}", degree, u8::from(weights.is_some()))?;
            for p in ctrl {
                write!(out, " {} {}", p.x, p.y)?;
            }
            for x in knots.into_iter().chain(weights.unwrap_or_default()) {
                write!(out, " {x}")?;
            }
            Ok(())
        }
        PathShape::BulgedPolyline { vertices, closed } => {
            write!(out, " P {} {}", u8::from(closed), vertices.len())?;
            for v in vertices {
                write!(out, " {} {} {}", v.at.x, v.at.y, v.bulge)?;
            }
            Ok(())
        }
    }
}

fn run(
    row: &mut SplitWhitespace,
    out: &mut impl Write,
    elapsed: &mut std::time::Duration,
) -> Result<(), dxf::PathRefusal> {
    let op = row.next().unwrap();
    let closed = number(row) != 0.;
    let style = match row.next().unwrap() {
        "P" => PathStyle::Polyline,
        "A" => PathStyle::Arcs { tolerance_mm: 1e-3 },
        "X" => PathStyle::Arcs {
            tolerance_mm: 1e-12,
        },
        _ => PathStyle::Exact,
    };
    let encoder: fn(f64) -> Option<f64> = match row.next().unwrap() {
        "R" => |x| Some((x * 100.).round() / 100.),
        "F" => |x| (x.abs() < 10.).then_some(x),
        _ => Some,
    };
    let encoding = ScalarEncoding {
        length: encoder,
        dimensionless: encoder,
        min_ellipse_ratio: 1e-6,
        turn_snap_radians: 1e-10,
    };
    let n = number(row) as usize;
    if op == "bounds" {
        let budget = number(row) as usize;
        let vertices = (0..n).map(|_| dxf::PathVertex {
            at: point(row),
            bulge: number(row),
        });
        let b = dxf::bulged_bounds(vertices, n, closed, 200000, budget)?;
        write!(out, "D {} {} {} {}", b.min.x, b.min.y, b.max.x, b.max.y).unwrap();
        return Ok(());
    }
    let path: Vec<_> = (0..n).map(|_| piece(row)).collect();
    let data = match op {
        "path" => {
            let start = std::time::Instant::now();
            let shapes = dxf::path_shapes(&path, closed, style, encoding);
            *elapsed += start.elapsed();
            shapes?
        }
        "match" => dxf::recognized_path(&path, closed, style, encoding)?
            .into_iter()
            .collect(),
        "exact" => vec![dxf::exact_piece(&path[0], 7, 13, encoding)?],
        "admit" => {
            dxf::admit_path(&path, style)?;
            vec![]
        }
        "piece" => {
            dxf::admit_piece(&path[0], 7, 13)?;
            vec![]
        }
        _ => panic!("operation"),
    };
    write!(out, "K {}", data.len()).unwrap();
    for s in data {
        shape(out, s).unwrap();
    }
    Ok(())
}

fn main() {
    let mut elapsed = std::time::Duration::ZERO;
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        if let Err(err) = run(&mut line.split_whitespace(), &mut out, &mut elapsed) {
            let (i, n) = err.piece.unwrap_or((0, 0));
            write!(out, "R {i} {n} {}", err.reason.replace(' ', "_")).unwrap();
        }
        writeln!(out).unwrap();
    }
    eprintln!("path_ns {}", elapsed.as_nanos());
}
