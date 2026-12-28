//! Query the pinned SolidCore drawing API on the same native nets as C++.
use cp::Projection;
use solidcore_ops::{conic_projection as cp, spline_projection as sp};
use solidcore_record::{
    brep::{Brep, Curve, Edge, Vertex},
    Plane, Seg2, Vec2, Vec3,
};
use sp::{PlanarPiece as Piece, PlanarSpline as Net};
use std::io::{self, BufRead, Write};
use std::str::SplitWhitespace;

fn val(it: &mut SplitWhitespace<'_>) -> f64 {
    it.next().unwrap().parse().unwrap()
}
fn count(it: &mut SplitWhitespace<'_>) -> usize {
    it.next().unwrap().parse().unwrap()
}
fn buffer(it: &mut SplitWhitespace<'_>) -> Vec<f64> {
    (0..count(it)).map(|_| val(it)).collect()
}
fn uv(it: &mut SplitWhitespace<'_>) -> Vec2 {
    Vec2::new(val(it), val(it))
}
fn xyz(it: &mut SplitWhitespace<'_>) -> Vec3 {
    Vec3::new(val(it), val(it), val(it))
}
fn points(it: &mut SplitWhitespace<'_>) -> Vec<Vec2> {
    (0..count(it)).map(|_| uv(it)).collect()
}
fn net(it: &mut SplitWhitespace<'_>) -> Net {
    Net {
        degree: count(it),
        points: points(it),
        knots: buffer(it),
        weights: buffer(it),
    }
}
fn piece(it: &mut SplitWhitespace<'_>) -> Piece {
    match count(it) {
        1 => Piece::Seg(Seg2::Line {
            a: uv(it),
            b: uv(it),
        }),
        2 => Piece::Seg(Seg2::Arc {
            center: uv(it),
            radius: val(it),
            start: val(it),
            sweep: val(it),
        }),
        3 => Piece::Spline(net(it)),
        4 => Piece::Seg(Seg2::Cubic {
            p0: uv(it),
            p1: uv(it),
            p2: uv(it),
            p3: uv(it),
        }),
        _ => panic!(),
    }
}
fn spatial(it: &mut SplitWhitespace<'_>) -> Curve {
    let knots = buffer(it);
    let h: Vec<_> = (0..count(it))
        .map(|_| [val(it), val(it), val(it), val(it)])
        .collect();
    if h.iter().all(|v| v[3] == 1.) {
        Curve::Spline {
            knots,
            points: h.into_iter().map(|p| [p[0], p[1], p[2]]).collect(),
        }
    } else {
        Curve::RationalSpline {
            knots,
            homogeneous: h,
        }
    }
}
fn record(out: &mut Vec<f64>, s: Net, implicit: bool) {
    out.extend([
        3.,
        s.degree as f64,
        implicit as u8 as f64,
        s.points.len() as f64,
    ]);
    for p in s.points {
        out.extend([p.x, p.y]);
    }
    for v in [s.knots, s.weights] {
        out.push(v.len() as f64);
        out.extend(v);
    }
}
fn seg(out: &mut Vec<f64>, s: Seg2) {
    match s {
        Seg2::Line { a, b } => out.extend([1., a.x, a.y, b.x, b.y]),
        Seg2::Arc {
            center,
            radius,
            start,
            sweep,
        } => out.extend([2., center.x, center.y, radius, start, sweep]),
        _ => panic!(),
    }
}
fn images(out: &mut Vec<f64>, g: Option<Vec<Projection>>) {
    let Some(images) = g else {
        out.push(-1.);
        return;
    };
    out.push(images.len() as f64);
    for v in images {
        match v {
            Projection::Point(p) => out.extend([0., p.x, p.y]),
            Projection::Line(a, b) => out.extend([1., a.x, a.y, b.x, b.y]),
            Projection::Segment(s) => seg(out, s),
            Projection::Spline {
                spline, implicit, ..
            } => record(out, spline, implicit),
            Projection::Conic { a, apex, b, rho } => {
                out.extend([4., a.x, a.y, apex.x, apex.y, b.x, b.y, rho])
            }
            Projection::Ellipse {
                center,
                major,
                minor,
            } => out.extend([5., center.x, center.y, major.x, major.y, minor]),
        }
    }
}
fn main() {
    let mut stdout = io::BufWriter::new(io::stdout().lock());
    let mut elapsed = std::time::Duration::ZERO;
    for line in io::stdin().lock().lines() {
        let row = line.unwrap();
        let mut it = row.split_whitespace();
        let mode = count(&mut it);
        let plane = Plane {
            origin: xyz(&mut it),
            x: xyz(&mut it),
            y: xyz(&mut it),
        };
        let tol = val(&mut it);
        let limit = count(&mut it);
        let cap = val(&mut it);
        let mut work = count(&mut it);
        let mut nets = count(&mut it);
        let mut out = Vec::new();
        match mode {
            0 | 1 => {
                let pieces: Vec<_> = (0..count(&mut it)).map(|_| piece(&mut it)).collect();
                let begin = std::time::Instant::now();
                let g = if mode == 0 {
                    cp::classify_pieces(&plane, &pieces, limit, cap)
                } else {
                    cp::classify_pieces_within(&plane, &pieces, limit, cap, &mut nets)
                };
                elapsed += begin.elapsed();
                images(&mut out, g.ok());
            }
            2 => {
                let s = net(&mut it);
                let picks = points(&mut it);
                let begin = std::time::Instant::now();
                let g = sp::split_spline_at(&s, &picks, tol);
                elapsed += begin.elapsed();
                match g {
                    Err(_) => out.push(-1.),
                    Ok(None) => out.push(0.),
                    Ok(Some(v)) => {
                        out.push(v.len() as f64);
                        for p in v {
                            record(&mut out, p, false);
                        }
                    }
                }
            }
            3..=5 => {
                let curve = spatial(&mut it);
                let range = [val(&mut it), val(&mut it)];
                let forward = count(&mut it) != 0;
                let ends = [xyz(&mut it), xyz(&mut it)];
                let begin = std::time::Instant::now();
                if mode == 5 {
                    let g = sp::projected_part(&curve, range, ends, &plane, tol, limit, cap);
                    elapsed += begin.elapsed();
                    images(&mut out, g.ok().map(Option::unwrap_or_default));
                } else {
                    let g = if mode == 3 {
                        sp::project_curve(&curve, range, forward, ends, &plane, tol, &mut work)
                    } else {
                        sp::project_curve_within(
                            &curve, range, forward, ends, &plane, tol, &mut work, &mut nets,
                        )
                    };
                    elapsed += begin.elapsed();
                    let g = g.unwrap_or_default();
                    out.push(g.len() as f64);
                    for p in g {
                        match p {
                            Piece::Spline(s) => record(&mut out, s, false),
                            Piece::Seg(s) => seg(&mut out, s),
                        }
                    }
                }
            }
            6 | 7 => {
                let kind = count(&mut it);
                let mut edges = Vec::new();
                let mut vertices = Vec::new();
                if kind != 0 {
                    let a = [val(&mut it), val(&mut it), val(&mut it)];
                    let b = [val(&mut it), val(&mut it), val(&mut it)];
                    let tolerance = val(&mut it);
                    let interval = [val(&mut it), val(&mut it)];
                    let curve = if kind == 1 {
                        Curve::Line { start: a, end: b }
                    } else {
                        spatial(&mut it)
                    };
                    for point in [a, b] {
                        vertices.push(Vertex { point, tolerance });
                    }
                    edges.push(Edge {
                        curve,
                        nurbs: None,
                        interval,
                        vertices: [0, 1],
                        tolerance,
                        uses: vec![],
                    });
                }
                let body = Brep {
                    version: 1,
                    tolerance: 1e-6,
                    regions: vec![],
                    shells: vec![],
                    faces: vec![],
                    edges,
                    vertices,
                };
                let begin = std::time::Instant::now();
                let g = if mode == 6 {
                    sp::projected_edge(&body, &plane, 0, tol, limit, cap)
                } else {
                    sp::projected_edge_within(&body, &plane, 0, tol, limit, cap, &mut nets)
                };
                elapsed += begin.elapsed();
                images(&mut out, g.ok().map(Option::unwrap_or_default));
            }
            _ => panic!(),
        }
        assert!(it.next().is_none());
        write!(stdout, "{work} {nets}").unwrap();
        for x in out {
            write!(stdout, " {x}").unwrap();
        }
        writeln!(stdout).unwrap();
    }
    if std::env::args().nth(1).as_deref() == Some("--timing") {
        eprintln!("{}", elapsed.as_nanos());
    }
}
