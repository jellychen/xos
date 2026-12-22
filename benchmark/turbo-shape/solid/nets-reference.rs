//! Compares unmodified SolidCore face net extraction and diagnostics on stored patches.
use solidcore_ops::surface_cvs::{
    face_net_check, face_surface_net, Direction, GapTrend, KnotCheck, KnotSkip,
};
use solidcore_record::brep::{Brep, Face, Loop, Surface};
use std::io::{self, BufRead, Write};

fn main() {
    let timing = std::env::args().nth(1).as_deref() == Some("--time");
    solidcore_ops::session::set_thread_fixes(
        solidcore_kernel::kernel::UpstreamFixes::NAMES
            .iter()
            .copied(),
    )
    .unwrap();
    let mut out = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let mut data = line.split_whitespace().map(|s| s.parse::<f64>().unwrap());
        let mut value = || data.next().unwrap();
        let nu = value() as usize;
        let nv = value() as usize;
        let p = value() as usize;
        let q = value() as usize;
        let coincident = value();
        let tol = value();
        let u_knots = (0..nu + p + 1).map(|_| value()).collect::<Vec<_>>();
        let v_knots = (0..nv + q + 1).map(|_| value()).collect::<Vec<_>>();
        let domain = [[u_knots[p], u_knots[nu]], [v_knots[q], v_knots[nv]]];
        let rows = (0..nu)
            .map(|_| {
                (0..nv)
                    .map(|_| [value(), value(), value(), value()])
                    .collect::<Vec<_>>()
            })
            .collect::<Vec<_>>();
        let surface = if rows.iter().flatten().any(|h| h[3] != 1.) {
            Surface::RationalSpline {
                u_knots,
                v_knots,
                homogeneous: rows,
            }
        } else {
            let points = rows
                .into_iter()
                .map(|r| r.into_iter().map(|[x, y, z, _]| [x, y, z]).collect())
                .collect();
            Surface::Spline {
                u_knots,
                v_knots,
                points,
            }
        };
        let face = Face {
            surface,
            nurbs: None,
            domain,
            loops: vec![Loop::Edges { edges: vec![] }],
        };
        let body = Brep {
            version: 1,
            tolerance: coincident,
            regions: vec![],
            shells: vec![],
            faces: vec![face],
            edges: vec![],
            vertices: vec![],
        };
        if timing {
            let mut seen = 0;
            let start = std::time::Instant::now();
            for _ in 0..8 {
                let c = face_net_check(&body, 0, 65536, tol).unwrap();
                seen += c.net.net.points.len() + c.findings.near.len() + c.findings.creases.len();
            }
            let elapsed = start.elapsed().as_nanos();
            writeln!(out, "{elapsed} {seen}").unwrap();
            continue;
        }
        let read = face_surface_net(&body, 0, 65536).unwrap();
        let c = face_net_check(&body, 0, 65536, tol).unwrap();
        assert_eq!(read, c.net);
        let n = read.net;
        macro_rules! emit{($($x:expr),+)=>{$(write!(out,"{} ",$x).unwrap();)+};}
        macro_rules! sep {
            () => {
                write!(out, "| ").unwrap()
            };
        }
        emit!(n.rows, n.cols, read.rational as u8);
        for (i, p) in n.points.iter().enumerate() {
            emit!(p[0], p[1], p[2], n.weights.get(i).copied().unwrap_or(1.));
        }
        sep!();
        for d in 0..2 {
            emit!(
                n.degree[d],
                n.clamped[d] as u8,
                n.periodic[d] as u8,
                n.domain[d][0],
                n.domain[d][1]
            );
            for k in &n.knots[d] {
                emit!(k);
            }
        }
        emit!(n.ties.len());
        for g in n.ties {
            emit!(g.len());
            for (i, j) in g {
                emit!(i, j);
            }
        }
        sep!();
        let f = c.findings;
        emit!(
            f.spacing,
            f.near_limit,
            f.crease_limit,
            f.near_truncated as u8,
            f.near.len()
        );
        for a in f.near {
            emit!(
                a.a.0,
                a.a.1,
                a.b.0,
                a.b.1,
                a.distance,
                a.midpoint.x,
                a.midpoint.y,
                a.midpoint.z,
                a.join_bound.unwrap_or(-1.)
            );
        }
        sep!();
        emit!(f.creases.len());
        for r in f.creases {
            let trend = match r.law.trend {
                GapTrend::Steady => 0,
                GapTrend::Rising => 1,
                GapTrend::Falling => 2,
                GapTrend::Turning => 3,
            };
            emit!(
                (r.direction == Direction::V) as u8,
                r.lines[0],
                r.lines[1],
                r.run[0],
                r.run[1],
                r.turns,
                r.parameter,
                r.multiplicity,
                r.midpoint.x,
                r.midpoint.y,
                r.midpoint.z,
                trend,
                r.law.start,
                r.law.end
            );
            if let Some([a, b]) = r.law.hard {
                emit!(a, b);
            } else {
                emit!(-1, -1);
            }
            emit!(r.gaps.len());
            for g in r.gaps {
                emit!(g.index, g.position, g.gap);
            }
            emit!(r.outliers.len());
            for o in r.outliers {
                emit!(
                    o.index,
                    o.point.0,
                    o.point.1,
                    o.gap,
                    o.law_gap,
                    o.off,
                    o.along,
                    o.across,
                    o.along_run as u8
                );
            }
        }
        sep!();
        match c.knots {
            KnotCheck::NoneRemovable => {
                emit!(0);
            }
            KnotCheck::Skipped(reason) => {
                let code = match reason {
                    KnotSkip::Rational => 2,
                    KnotSkip::Unclamped => 3,
                    KnotSkip::Tolerance => 4,
                    KnotSkip::PastTolerance => 5,
                    KnotSkip::Failed => 6,
                };
                emit!(code);
            }
            KnotCheck::Removable {
                removed,
                count,
                bound,
            } => {
                emit!(1, count[0], count[1], bound);
                for dim in removed {
                    emit!(dim.len());
                    for k in dim {
                        emit!(k.value, k.times);
                    }
                }
            }
        }
        writeln!(out).unwrap();
    }
}
