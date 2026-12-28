//! Driver for bridge-reference.py. Body retains only the two input records and solved net.

use cad_geom::det::DetMath;
use cad_geom::vec_geom::Vec3Geom;
use solidcore_nurbs::plan::EvalSurface;
use solidcore_ops::eval_curve::ExactCurve;
use solidcore_ops::eval_surface::ExactSurface;
use solidcore_record::{Vec3, brep::Brep};
use std::io::{self, BufRead};
use surfaces::Chain;

#[derive(Debug)]
enum KernelError {
    Failed(String),
    Invalid(String),
}
type Result<T> = std::result::Result<T, KernelError>;
type SplineResult<T> = std::result::Result<T, SplineError>;
enum SplineError {
    Invalid(String),
}
impl std::fmt::Display for SplineError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        let Self::Invalid(msg) = self;
        f.write_str(msg)
    }
}
#[derive(Clone, Copy)]
struct Continuity(usize);
impl Continuity {
    fn conditions(self) -> usize {
        self.0 + 1
    }
}
enum Construction {
    Bridge,
}
mod continuity_order {
    use super::*;
    pub fn built_by(g: Continuity, _: Construction) -> Result<()> {
        if g.0 > 3 {
            return Err(KernelError::Invalid("order".into()));
        }
        Ok(())
    }
}
mod solidcraft_geom {
    pub mod bspline {
        pub const MAX_SPLINE_DEGREE: usize = 16;
    }
}
enum Body {
    Solid(Brep, f64),
    Sheet(EvalSurface),
}
impl Body {
    fn record(&self) -> &Brep {
        let Body::Solid(r, _) = self else { panic!() };
        r
    }
    fn require_brep(&self, _: &str) -> Result<()> {
        self.record();
        Ok(())
    }
    fn size(&self) -> f64 {
        let Body::Solid(_, d) = self else { panic!() };
        *d
    }
    fn point(&self, [u, v]: [f64; 2]) -> Option<Vec3> {
        let Body::Sheet(p) = self else { panic!() };
        let (q, _, _) = p.derivs(u, v)?;
        Some(Vec3::new(q.x, q.y, q.z))
    }
}
fn the_face(made: &Body) -> Result<(&Body, [[f64; 2]; 2])> {
    Ok((made, [[0., 1.]; 2]))
}

// INSERT_PINNED_SOLVER

fn main() {
    for line in io::stdin().lock().lines() {
        let line = line.unwrap();
        let a: Vec<f64> = line
            .split_whitespace()
            .map(|s| s.parse().unwrap())
            .collect();
        let vector = |i: usize| Vec3::new(a[i], a[i + 1], a[i + 2]);
        let solid = |i: usize| {
            let r =
                solidcore_ops::make_box([a[i], a[i + 1], a[i + 2]], [a[i + 3], a[i + 4], a[i + 5]])
                    .unwrap();
            Body::Solid(r.to_record().unwrap().0, vector(i + 3).len())
        };
        let pair = |i: usize| (a[i] != 0.).then_some([vector(i + 1), vector(i + 4)]);
        let mut i = 31;
        let mut picks = || {
            let n = a[i] as usize;
            i += 1;
            let out: Vec<_> = (0..n).map(|j| vector(i + 3 * j)).collect();
            i += 3 * n;
            out
        };
        let result = blend_between(
            &solid(0),
            &picks(),
            &solid(6),
            &picks(),
            [Continuity(a[12] as usize), Continuity(a[13] as usize)],
            [a[14], a[15]],
            pair(17),
            pair(24),
            a[16] as usize,
            false,
        );
        match result {
            Ok((
                Body::Sheet(EvalSurface::Nurbs {
                    degree,
                    knots,
                    ctrl,
                    ..
                }),
                gap,
            )) => {
                print!("{} {} {:.17e}", degree[0], degree[1], gap);
                for x in knots.iter().flatten() {
                    print!(" {:.17e}", x);
                }
                for p in ctrl {
                    for x in &p[..3] {
                        print!(" {:.17e}", x);
                    }
                }
                println!();
            }
            Err(_) => println!("refused"),
            _ => panic!(),
        }
    }
}
